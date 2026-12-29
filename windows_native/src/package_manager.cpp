#include "atl/package_manager.h"
#include "atl/android_services.h"

#include <algorithm>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace atl::android {
namespace {

bool valid_installed_package_id(const std::string& name) noexcept {
  return AppSandbox::valid_package_name(name) && name.find('.') != std::string::npos;
}

bool is_regular_non_link(const std::filesystem::path& path, const char* description) {
  std::error_code ec;
  const auto status = std::filesystem::symlink_status(path, ec);
  if (ec) {
    if (ec == std::errc::no_such_file_or_directory) return false;
    throw PackageManagerError(std::string("cannot inspect ") + description + ": " + ec.message());
  }
  if (std::filesystem::is_symlink(status)) {
    throw PackageManagerError(std::string("refusing symbolic link for ") + description);
  }
#ifdef _WIN32
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    throw PackageManagerError(std::string("refusing Windows reparse point for ") + description);
  }
#endif
  return std::filesystem::is_regular_file(status);
}

bool is_directory_non_link(const std::filesystem::path& path, const char* description) {
  std::error_code ec;
  const auto status = std::filesystem::symlink_status(path, ec);
  if (ec) {
    if (ec == std::errc::no_such_file_or_directory) return false;
    throw PackageManagerError(std::string("cannot inspect ") + description + ": " + ec.message());
  }
  if (std::filesystem::is_symlink(status)) {
    throw PackageManagerError(std::string("refusing symbolic link for ") + description);
  }
#ifdef _WIN32
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    throw PackageManagerError(std::string("refusing Windows reparse point for ") + description);
  }
#endif
  return std::filesystem::is_directory(status);
}

}  // namespace

PackageManagerService::PackageManagerService(std::filesystem::path install_root) {
  if (install_root.empty()) throw PackageManagerError("package install root must not be empty");
  std::error_code ec;
  std::filesystem::create_directories(install_root, ec);
  if (ec) throw PackageManagerError("cannot create package install root: " + ec.message());
  install_root_ = std::filesystem::weakly_canonical(install_root, ec);
  if (ec || !std::filesystem::is_directory(install_root_)) {
    throw PackageManagerError("package install root is not a valid directory");
  }
  refresh();
}

PackageRecord PackageManagerService::install(const std::filesystem::path& apk_path) {
  try {
    const auto staged = apk::stage_apk(apk_path, install_root_);
    refresh();
    const auto record = get_package_info(staged.summary.package_name);
    if (!record) throw PackageManagerError("staged package was not visible after catalogue refresh");
    return *record;
  } catch (const PackageManagerError&) {
    throw;
  } catch (const std::exception& error) {
    throw PackageManagerError(std::string("package install failed: ") + error.what());
  }
}

bool PackageManagerService::uninstall(const std::string& package_name) {
  if (!valid_installed_package_id(package_name)) throw PackageManagerError("invalid package identifier");
  try {
    const bool removed = apk::uninstall_staged_package(package_name, install_root_);
    if (removed) refresh();
    return removed;
  } catch (const PackageManagerError&) {
    throw;
  } catch (const std::exception& error) {
    throw PackageManagerError(std::string("package uninstall failed: ") + error.what());
  }
}

void PackageManagerService::refresh() {
  std::vector<PackageRecord> discovered;
  std::error_code ec;
  std::filesystem::directory_iterator iterator(install_root_, ec);
  if (ec) throw PackageManagerError("cannot enumerate installed packages: " + ec.message());
  for (const auto& item : iterator) {
    const auto name = item.path().filename().string();
    if (!valid_installed_package_id(name)) continue; // Ignore transaction temp/backup and unrelated directories.
    if (!is_directory_non_link(item.path(), "package install directory")) continue;

    const auto base_apk = item.path() / "base.apk";
    const auto metadata = item.path() / "package.ini";
    if (!is_regular_non_link(base_apk, "staged base.apk") ||
        !is_regular_non_link(metadata, "package metadata")) {
      throw PackageManagerError("installed package directory is incomplete: " + name);
    }
    const auto data_dir = item.path() / "data";
    if (!is_directory_non_link(data_dir, "package data directory")) {
      throw PackageManagerError("installed package data directory is missing: " + name);
    }
    const auto summary = apk::inspect_apk(base_apk);
    if (summary.package_name != name) {
      throw PackageManagerError("staged APK package name does not match its directory: " + name);
    }
    discovered.push_back(PackageRecord{summary, item.path(), base_apk, data_dir});
  }
  std::sort(discovered.begin(), discovered.end(), [](const auto& left, const auto& right) {
    return left.info.package_name < right.info.package_name;
  });
  std::lock_guard lock(mutex_);
  packages_ = std::move(discovered);
}

std::optional<PackageRecord> PackageManagerService::get_package_info(const std::string& package_name) const {
  if (!valid_installed_package_id(package_name)) return std::nullopt;
  std::lock_guard lock(mutex_);
  const auto it = std::lower_bound(packages_.begin(), packages_.end(), package_name,
      [](const PackageRecord& record, const std::string& value) {
        return record.info.package_name < value;
      });
  if (it == packages_.end() || it->info.package_name != package_name) return std::nullopt;
  return *it;
}

std::vector<PackageRecord> PackageManagerService::installed_packages() const {
  std::lock_guard lock(mutex_);
  return packages_;
}

std::vector<LaunchTarget> PackageManagerService::resolve_launcher(
    const std::optional<std::string>& package_name) const {
  std::vector<PackageRecord> snapshot;
  {
    std::lock_guard lock(mutex_);
    snapshot = packages_;
  }
  if (package_name && !valid_installed_package_id(*package_name)) {
    throw PackageManagerError("invalid package identifier for launcher resolution");
  }
  std::vector<LaunchTarget> result;
  for (const auto& package : snapshot) {
    if (package_name && package.info.package_name != *package_name) continue;
    for (const auto& activity : package.info.launchable_activities) {
      result.push_back(LaunchTarget{package.info.package_name, activity, package.info.application_label});
    }
  }
  return result;
}

}  // namespace atl::android
