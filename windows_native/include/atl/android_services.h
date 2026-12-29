#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace atl::android {

class ServiceError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Host-side private-data area for an Android package. This supplies safe path
// resolution and file access; it is not a complete emulated /data filesystem.
class AppSandbox final {
 public:
  AppSandbox(std::filesystem::path root, std::string package_name);

  [[nodiscard]] const std::string& package_name() const noexcept { return package_name_; }
  [[nodiscard]] const std::filesystem::path& data_directory() const noexcept { return data_directory_; }
  [[nodiscard]] std::filesystem::path resolve(std::string_view relative_path) const;
  void write_file(std::string_view relative_path, const std::vector<std::uint8_t>& contents) const;
  [[nodiscard]] std::vector<std::uint8_t> read_file(std::string_view relative_path,
                                                     std::uint64_t max_bytes = 64ULL * 1024ULL * 1024ULL) const;
  [[nodiscard]] bool remove_file(std::string_view relative_path) const;

  [[nodiscard]] static bool valid_package_name(std::string_view package_name) noexcept;

 private:
  void reject_reparse_components(const std::filesystem::path& target) const;
  std::string package_name_;
  std::filesystem::path data_directory_;
};

// Runtime permissions are package-scoped and may only be granted if the APK
// declares them. This is a host-side permission gate, not Android's complete
// permission controller or AppOps implementation.
class PermissionService final {
 public:
  void register_manifest_permissions(std::string package_name,
                                      const std::vector<std::string>& declared_permissions);
  [[nodiscard]] bool grant(std::string_view package_name, std::string_view permission);
  [[nodiscard]] bool revoke(std::string_view package_name, std::string_view permission);
  [[nodiscard]] bool is_granted(std::string_view package_name,
                                std::string_view permission) const;
  [[nodiscard]] std::vector<std::string> declared(std::string_view package_name) const;

 private:
  struct PackagePermissions {
    std::set<std::string> declared;
    std::set<std::string> granted;
  };
  mutable std::mutex mutex_;
  std::map<std::string, PackagePermissions> packages_;
};

class SystemClock final {
 public:
  [[nodiscard]] static std::uint64_t elapsed_realtime_nanos() noexcept;
  [[nodiscard]] static std::uint64_t wall_time_millis() noexcept;
};

// Small, explicit lifecycle state machine used by a future Activity/runtime
// adapter. It validates transitions but does not implement Android Activity.
enum class LifecycleState { stopped, created, resumed, paused, destroyed };

class AppLifecycle final {
 public:
  void start();
  void resume();
  void pause();
  void stop();
  [[nodiscard]] LifecycleState state() const noexcept { return state_; }

 private:
  LifecycleState state_ = LifecycleState::stopped;
};

}  // namespace atl::android
