#pragma once

#include "atl/apk_inspector.h"

#include <filesystem>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace atl::android {

class PackageManagerError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct PackageRecord {
  apk::ApkSummary info;
  std::filesystem::path install_directory;
  std::filesystem::path base_apk;
  std::filesystem::path data_directory;
};

struct LaunchTarget {
  std::string package_name;
  std::string activity_name;
  std::string label;
};

// Host-side installed-package catalogue. It safely stages and indexes APKs,
// reports package metadata and resolves only the MAIN/LAUNCHER activities
// currently extracted by the APK manifest parser. This is not Android's
// PackageManager/Binder implementation and cannot launch the APK.
class PackageManagerService final {
 public:
  explicit PackageManagerService(std::filesystem::path install_root);

  [[nodiscard]] PackageRecord install(const std::filesystem::path& apk_path);
  [[nodiscard]] bool uninstall(const std::string& package_name);
  void refresh();
  [[nodiscard]] std::optional<PackageRecord> get_package_info(const std::string& package_name) const;
  [[nodiscard]] std::vector<PackageRecord> installed_packages() const;
  [[nodiscard]] std::vector<LaunchTarget> resolve_launcher(
      const std::optional<std::string>& package_name = std::nullopt) const;
  [[nodiscard]] const std::filesystem::path& install_root() const noexcept { return install_root_; }

 private:
  std::filesystem::path install_root_;
  mutable std::mutex mutex_;
  std::vector<PackageRecord> packages_;
};

}  // namespace atl::android
