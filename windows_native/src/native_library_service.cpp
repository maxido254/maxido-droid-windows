#include "atl/native_library_service.h"

#include "atl/apk_inspector.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace atl::android {
namespace {

struct PendingLibrary {
  std::string file_name;
  std::string soname;
  std::vector<std::string> needed;
  std::vector<std::uint8_t> bytes;
};

bool safe_soname(std::string_view name) noexcept {
  if (name.empty() || name.size() > 255 || name == "." || name == "..") return false;
  return std::all_of(name.begin(), name.end(), [](unsigned char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
           (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.' || ch == '+';
  });
}

bool regular_file_exists(const std::filesystem::path& path) {
  std::error_code ec;
  const auto status = std::filesystem::symlink_status(path, ec);
  if (ec == std::errc::no_such_file_or_directory) return false;
  if (ec) throw NativeLibraryError("cannot inspect existing native library: " + ec.message());
  if (std::filesystem::is_symlink(status) || !std::filesystem::is_regular_file(status)) {
    throw NativeLibraryError("existing native library target is not a regular file");
  }
  return true;
}

}  // namespace

bool NativeLibraryService::valid_library_file_name(std::string_view name) noexcept {
  if (name.size() < 7 || name.size() > 255 || !name.starts_with("lib") || !name.ends_with(".so")) {
    return false;
  }
  return std::all_of(name.begin(), name.end(), [](unsigned char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
           (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.' || ch == '+';
  });
}

NativeInstallResult NativeLibraryService::install_from_apk(
    const std::filesystem::path& apk_path, AppSandbox& sandbox,
    const std::vector<elf::Abi>& preferred_abis) {
  if (preferred_abis.empty()) throw NativeLibraryError("at least one preferred ABI must be supplied");

  const auto apk = apk::inspect_apk(apk_path);
  if (apk.package_name != sandbox.package_name()) {
    throw NativeLibraryError("APK package does not match the target app sandbox");
  }

  elf::Abi selected = elf::Abi::unknown;
  std::string selected_name;
  for (const auto candidate : preferred_abis) {
    if (candidate == elf::Abi::unknown) continue;
    const std::string abi_folder(elf::abi_name(candidate));
    if (apk.native_libraries.contains(abi_folder)) {
      selected = candidate;
      selected_name = abi_folder;
      break;
    }
  }
  if (selected == elf::Abi::unknown) {
    throw NativeLibraryError("APK contains no native library ABI supported by the supplied preference list");
  }

  const auto& filenames = apk.native_libraries.at(selected_name);
  if (filenames.empty()) throw NativeLibraryError("selected ABI folder contains no native libraries");

  std::vector<PendingLibrary> pending;
  std::uint64_t total_bytes = 0;
  std::set<std::string> sonames;
  std::set<std::string> provided_names;
  for (const auto& filename : filenames) {
    if (!valid_library_file_name(filename)) {
      throw NativeLibraryError("unsafe or invalid native library filename in APK: " + filename);
    }
    const auto entry = "lib/" + selected_name + "/" + filename;
    auto bytes = apk::extract_apk_entry(apk_path, entry,
        static_cast<std::uint32_t>(kMaxLibraryBytes));
    if (bytes.empty()) throw NativeLibraryError("native library is empty: " + entry);
    if (bytes.size() > kMaxLibraryBytes || total_bytes > kMaxTotalBytes - bytes.size()) {
      throw NativeLibraryError("native library extraction exceeds configured size limits");
    }
    const auto info = elf::inspect_elf_bytes(bytes);
    if (info.abi != selected) {
      throw NativeLibraryError("ELF ABI does not match APK lib/ directory: " + entry);
    }
    const std::string soname = info.soname.empty() ? filename : info.soname;
    if (!safe_soname(soname)) throw NativeLibraryError("unsafe ELF SONAME in " + entry);
    if (!sonames.insert(soname).second) {
      throw NativeLibraryError("duplicate SONAME among APK native libraries: " + soname);
    }
    provided_names.insert(filename);
    provided_names.insert(soname);
    pending.push_back(PendingLibrary{filename, soname, info.needed_libraries, std::move(bytes)});
    total_bytes += pending.back().bytes.size();
  }

  std::set<std::string> external;
  for (const auto& library : pending) {
    for (const auto& dependency : library.needed) {
      if (!safe_soname(dependency)) throw NativeLibraryError("unsafe DT_NEEDED entry: " + dependency);
      if (!provided_names.contains(dependency)) external.insert(dependency);
    }
  }

  struct PreviousFile {
    std::string relative_path;
    bool existed = false;
    std::vector<std::uint8_t> contents;
  };
  std::vector<PreviousFile> previous;
  previous.reserve(pending.size());
  for (const auto& library : pending) {
    const std::string relative = "lib/" + selected_name + "/" + library.file_name;
    const auto target = sandbox.resolve(relative);
    PreviousFile old;
    old.relative_path = relative;
    old.existed = regular_file_exists(target);
    if (old.existed) old.contents = sandbox.read_file(relative, kMaxLibraryBytes);
    previous.push_back(std::move(old));
  }

  std::size_t attempted = 0;
  try {
    for (const auto& library : pending) {
      ++attempted;
      sandbox.write_file("lib/" + selected_name + "/" + library.file_name, library.bytes);
    }
  } catch (const std::exception& error) {
    for (std::size_t index = attempted; index > 0; --index) {
      const auto& old = previous[index - 1];
      try {
        if (old.existed) sandbox.write_file(old.relative_path, old.contents);
        else (void)sandbox.remove_file(old.relative_path);
      } catch (...) {
        // Preserve the original failure. The caller can detect residual files
        // during the next install audit rather than masking the root cause.
      }
    }
    throw NativeLibraryError(std::string("native library extraction transaction failed: ") + error.what());
  }

  NativeInstallResult result;
  result.selected_abi = selected;
  result.external_dependencies.assign(external.begin(), external.end());
  result.libraries.reserve(pending.size());
  for (const auto& library : pending) {
    const auto relative = std::filesystem::path("lib") / selected_name / library.file_name;
    result.libraries.push_back(InstalledNativeLibrary{
        library.file_name, library.soname, library.needed,
        sandbox.resolve(relative.generic_string()), library.bytes.size()});
  }
  return result;
}

}  // namespace atl::android
