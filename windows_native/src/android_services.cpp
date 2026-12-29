#include "atl/android_services.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <chrono>
#include <fstream>
#include <limits>
#include <iterator>
#include <stdexcept>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace atl::android {
namespace {

bool is_install_time_permission(std::string_view value) {
  // A small allow-list of Android normal permissions used by host services.
  // Dangerous/runtime permissions are never auto-granted here.
  static constexpr std::string_view normal_permissions[] = {
      "android.permission.INTERNET",
      "android.permission.ACCESS_NETWORK_STATE",
      "android.permission.ACCESS_WIFI_STATE",
      "android.permission.WAKE_LOCK",
      "android.permission.VIBRATE"};
  return std::find(std::begin(normal_permissions), std::end(normal_permissions), value) !=
         std::end(normal_permissions);
}

bool valid_permission_name(std::string_view value) {
  if (value.empty() || value.size() > 512) return false;
  return std::all_of(value.begin(), value.end(), [](unsigned char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
           (ch >= '0' && ch <= '9') || ch == '_' || ch == '.';
  });
}

bool is_within(const std::filesystem::path& base, const std::filesystem::path& candidate) {
  auto b = base.begin();
  auto c = candidate.begin();
  for (; b != base.end(); ++b, ++c) {
    if (c == candidate.end() || *b != *c) return false;
  }
  return true;
}

}  // namespace

bool AppSandbox::valid_package_name(std::string_view package_name) noexcept {
  if (package_name.empty() || package_name.size() > 255) return false;
  bool segment_start = true;
  std::size_t segment_length = 0;
  for (const unsigned char ch : package_name) {
    if (ch == '.') {
      if (segment_start || segment_length == 0) return false;
      segment_start = true;
      segment_length = 0;
      continue;
    }
    const bool alpha = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_';
    const bool digit = ch >= '0' && ch <= '9';
    if (segment_start && !alpha) return false;
    if (!alpha && !digit) return false;
    segment_start = false;
    ++segment_length;
  }
  return !segment_start && segment_length > 0;
}

AppSandbox::AppSandbox(std::filesystem::path root, std::string package_name)
    : package_name_(std::move(package_name)) {
  if (!valid_package_name(package_name_)) throw ServiceError("invalid Android package name for app sandbox");
  if (root.empty()) throw ServiceError("app sandbox root must not be empty");
  std::error_code ec;
  std::filesystem::create_directories(root, ec);
  if (ec) throw ServiceError("could not create app sandbox root: " + ec.message());
  const auto canonical_root = std::filesystem::weakly_canonical(root, ec);
  if (ec) throw ServiceError("could not canonicalize app sandbox root: " + ec.message());
  data_directory_ = canonical_root / package_name_ / "data";
  std::filesystem::create_directories(data_directory_, ec);
  if (ec) throw ServiceError("could not create app data directory: " + ec.message());
  data_directory_ = std::filesystem::weakly_canonical(data_directory_, ec);
  if (ec || !is_within(canonical_root, data_directory_)) {
    throw ServiceError("app data directory escaped configured sandbox root");
  }
  reject_reparse_components(data_directory_);
}

void AppSandbox::reject_reparse_components(const std::filesystem::path& target) const {
  std::filesystem::path current;
  for (const auto& part : target) {
    current /= part;
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(current, ec);
    if (!ec && std::filesystem::is_symlink(status)) {
      throw ServiceError("symbolic links are not allowed inside app sandbox paths");
    }
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(current.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
      throw ServiceError("Windows reparse points are not allowed inside app sandbox paths");
    }
#endif
  }
}

std::filesystem::path AppSandbox::resolve(std::string_view relative_path) const {
  if (relative_path.empty()) return data_directory_;
  const std::string raw_path(relative_path);
  const std::filesystem::path relative{raw_path};
  const bool windows_drive_path = raw_path.size() >= 2 &&
      ((raw_path[0] >= 'A' && raw_path[0] <= 'Z') || (raw_path[0] >= 'a' && raw_path[0] <= 'z')) &&
      raw_path[1] == ':';
  const bool windows_unc_path = raw_path.rfind("\\\\", 0) == 0 || raw_path.rfind("//", 0) == 0;
  // Android app-relative paths use '/' separators. Reject backslashes rather
  // than let a Windows host reinterpret an otherwise harmless-looking name
  // as a path separator (or allow Linux tests to miss a Windows traversal).
  if (relative.is_absolute() || relative.has_root_name() || relative.has_root_directory() ||
      windows_drive_path || windows_unc_path || raw_path.find('\\') != std::string::npos) {
    throw ServiceError("absolute or Windows-rooted paths are not allowed in app-private storage");
  }
  for (const auto& part : relative) {
    if (part == ".." || part == "." || part.empty()) {
      throw ServiceError("path traversal or empty component rejected in app-private storage");
    }
  }
  const auto candidate = (data_directory_ / relative).lexically_normal();
  if (!is_within(data_directory_, candidate)) throw ServiceError("app-private path escaped data directory");
  reject_reparse_components(candidate);
  return candidate;
}

void AppSandbox::write_file(std::string_view relative_path,
                            const std::vector<std::uint8_t>& contents) const {
  if (relative_path.empty()) throw ServiceError("cannot write the app data directory itself");
  const auto target = resolve(relative_path);
  std::error_code ec;
  std::filesystem::create_directories(target.parent_path(), ec);
  if (ec) throw ServiceError("could not create app-private parent directory: " + ec.message());
  reject_reparse_components(target.parent_path());

  static std::atomic<std::uint64_t> sequence{0};
  const auto nonce = static_cast<std::uint64_t>(
      std::chrono::steady_clock::now().time_since_epoch().count()) ^
      sequence.fetch_add(1, std::memory_order_relaxed);
  auto temporary = target;
  temporary += ".atl-tmp-" + std::to_string(nonce);
#ifdef _WIN32
  HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    throw ServiceError("could not create exclusive app-private temporary file (Win32 error " +
                       std::to_string(GetLastError()) + ")");
  }
  std::size_t offset = 0;
  while (offset < contents.size()) {
    const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(
        contents.size() - offset, static_cast<std::size_t>(std::numeric_limits<DWORD>::max())));
    DWORD written = 0;
    if (!WriteFile(file, contents.data() + offset, chunk, &written, nullptr) || written == 0) {
      const DWORD error = GetLastError();
      CloseHandle(file);
      DeleteFileW(temporary.c_str());
      throw ServiceError("could not write app-private temporary file (Win32 error " +
                         std::to_string(error) + ")");
    }
    offset += written;
  }
  if (!FlushFileBuffers(file)) {
    const DWORD error = GetLastError();
    CloseHandle(file);
    DeleteFileW(temporary.c_str());
    throw ServiceError("could not flush app-private temporary file (Win32 error " +
                       std::to_string(error) + ")");
  }
  CloseHandle(file);
  if (!MoveFileExW(temporary.c_str(), target.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const DWORD error = GetLastError();
    DeleteFileW(temporary.c_str());
    throw ServiceError("could not atomically commit app-private file (Win32 error " +
                       std::to_string(error) + ")");
  }
#else
  const int descriptor = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, S_IRUSR | S_IWUSR);
  if (descriptor < 0) {
    throw ServiceError("could not create exclusive app-private temporary file: " + std::string(std::strerror(errno)));
  }
  std::size_t offset = 0;
  while (offset < contents.size()) {
    const ssize_t written = ::write(descriptor, contents.data() + offset, contents.size() - offset);
    if (written < 0 && errno == EINTR) continue;
    if (written <= 0) {
      const int error = errno;
      ::close(descriptor);
      ::unlink(temporary.c_str());
      throw ServiceError("could not write app-private temporary file: " + std::string(std::strerror(error)));
    }
    offset += static_cast<std::size_t>(written);
  }
  if (::fsync(descriptor) != 0) {
    const int error = errno;
    ::close(descriptor);
    ::unlink(temporary.c_str());
    throw ServiceError("could not flush app-private temporary file: " + std::string(std::strerror(error)));
  }
  if (::close(descriptor) != 0) {
    const int error = errno;
    ::unlink(temporary.c_str());
    throw ServiceError("could not close app-private temporary file: " + std::string(std::strerror(error)));
  }
  if (::rename(temporary.c_str(), target.c_str()) != 0) {
    const int error = errno;
    ::unlink(temporary.c_str());
    throw ServiceError("could not atomically commit app-private file: " + std::string(std::strerror(error)));
  }
#endif
  reject_reparse_components(target);
}

std::vector<std::uint8_t> AppSandbox::read_file(std::string_view relative_path,
                                                std::uint64_t max_bytes) const {
  const auto target = resolve(relative_path);
  std::error_code ec;
  const auto size = std::filesystem::file_size(target, ec);
  if (ec) throw ServiceError("could not read app-private file size: " + ec.message());
  if (size > max_bytes || size > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
    throw ServiceError("app-private file exceeds configured read limit");
  }
  std::ifstream in(target, std::ios::binary);
  if (!in) throw ServiceError("could not open app-private file");
  std::vector<std::uint8_t> result(static_cast<std::size_t>(size));
  if (!result.empty()) in.read(reinterpret_cast<char*>(result.data()), static_cast<std::streamsize>(result.size()));
  if (!in && !result.empty()) throw ServiceError("could not read complete app-private file");
  return result;
}

bool AppSandbox::remove_file(std::string_view relative_path) const {
  if (relative_path.empty()) throw ServiceError("cannot remove app data directory through file API");
  const auto target = resolve(relative_path);
  std::error_code ec;
  const auto status = std::filesystem::symlink_status(target, ec);
  if (ec) {
    if (ec == std::errc::no_such_file_or_directory) return false;
    throw ServiceError("could not inspect app-private file before removal: " + ec.message());
  }
  if (!std::filesystem::is_regular_file(status) || std::filesystem::is_symlink(status)) {
    throw ServiceError("app-private remove_file only removes regular files");
  }
  const bool removed = std::filesystem::remove(target, ec);
  if (ec) throw ServiceError("could not remove app-private file: " + ec.message());
  return removed;
}

void PermissionService::register_manifest_permissions(
    std::string package_name, const std::vector<std::string>& declared_permissions) {
  if (!AppSandbox::valid_package_name(package_name)) throw ServiceError("invalid package name for permissions");
  PackagePermissions next;
  for (const auto& permission : declared_permissions) {
    if (!valid_permission_name(permission)) throw ServiceError("invalid permission identifier in manifest");
    next.declared.insert(permission);
  }
  std::lock_guard lock(mutex_);
  auto& current = packages_[std::move(package_name)];
  for (const auto& granted : current.granted) {
    if (next.declared.contains(granted)) next.granted.insert(granted);
  }
  for (const auto& permission : next.declared) {
    if (is_install_time_permission(permission)) next.granted.insert(permission);
  }
  current = std::move(next);
}

bool PermissionService::grant(std::string_view package_name, std::string_view permission) {
  std::lock_guard lock(mutex_);
  auto it = packages_.find(std::string(package_name));
  if (it == packages_.end() || !it->second.declared.contains(std::string(permission))) return false;
  it->second.granted.insert(std::string(permission));
  return true;
}

bool PermissionService::revoke(std::string_view package_name, std::string_view permission) {
  std::lock_guard lock(mutex_);
  auto it = packages_.find(std::string(package_name));
  return it != packages_.end() && it->second.granted.erase(std::string(permission)) != 0;
}

bool PermissionService::is_granted(std::string_view package_name, std::string_view permission) const {
  std::lock_guard lock(mutex_);
  const auto it = packages_.find(std::string(package_name));
  return it != packages_.end() && it->second.granted.contains(std::string(permission));
}

std::vector<std::string> PermissionService::declared(std::string_view package_name) const {
  std::lock_guard lock(mutex_);
  const auto it = packages_.find(std::string(package_name));
  if (it == packages_.end()) return {};
  return {it->second.declared.begin(), it->second.declared.end()};
}

std::uint64_t SystemClock::elapsed_realtime_nanos() noexcept {
  return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::uint64_t SystemClock::wall_time_millis() noexcept {
  return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count());
}

void AppLifecycle::start() {
  if (state_ != LifecycleState::stopped) throw ServiceError("app lifecycle start is invalid in current state");
  state_ = LifecycleState::created;
}

void AppLifecycle::resume() {
  if (state_ != LifecycleState::created && state_ != LifecycleState::paused) {
    throw ServiceError("app lifecycle resume is invalid in current state");
  }
  state_ = LifecycleState::resumed;
}

void AppLifecycle::pause() {
  if (state_ != LifecycleState::resumed) throw ServiceError("app lifecycle pause is invalid in current state");
  state_ = LifecycleState::paused;
}

void AppLifecycle::stop() {
  if (state_ != LifecycleState::created && state_ != LifecycleState::paused) {
    throw ServiceError("app lifecycle stop is invalid in current state");
  }
  state_ = LifecycleState::destroyed;
}

}  // namespace atl::android
