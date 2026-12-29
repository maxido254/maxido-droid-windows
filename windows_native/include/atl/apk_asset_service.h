#pragma once

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace atl::android {

class AssetError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Read-only APK assets exposed through Android's assets/ namespace. Requests
// are validated and extracted in memory using the APK ZIP parser's CRC and
// bounds checks. This is not a resource-table or AssetManager implementation.
class ApkAssetService final {
 public:
  ApkAssetService(std::filesystem::path apk_path, std::string package_name);

  [[nodiscard]] const std::string& package_name() const noexcept { return package_name_; }
  [[nodiscard]] std::vector<std::uint8_t> read_asset(
      std::string_view relative_asset_path,
      std::uint32_t max_bytes = 64U * 1024U * 1024U) const;

  [[nodiscard]] static bool valid_asset_path(std::string_view path) noexcept;

 private:
  std::filesystem::path apk_path_;
  std::string package_name_;
};

}  // namespace atl::android
