#include "atl/apk_asset_service.h"

#include "atl/apk_inspector.h"
#include "atl/android_services.h"

#include <utility>

namespace atl::android {

ApkAssetService::ApkAssetService(std::filesystem::path apk_path, std::string package_name)
    : apk_path_(std::move(apk_path)), package_name_(std::move(package_name)) {
  if (apk_path_.empty()) throw AssetError("APK asset service requires an APK path");
  if (!AppSandbox::valid_package_name(package_name_)) {
    throw AssetError("APK asset service requires a valid Android package name");
  }
}

bool ApkAssetService::valid_asset_path(std::string_view path) noexcept {
  if (path.empty() || path.size() > 4096 || path.front() == '/' || path.front() == '\\' ||
      path.find('\\') != std::string_view::npos || path.find(':') != std::string_view::npos ||
      path.find('\0') != std::string_view::npos) {
    return false;
  }
  std::size_t segment_start = 0;
  while (segment_start <= path.size()) {
    const auto separator = path.find('/', segment_start);
    const auto segment_end = separator == std::string_view::npos ? path.size() : separator;
    const auto segment = path.substr(segment_start, segment_end - segment_start);
    if (segment.empty() || segment == "." || segment == "..") return false;
    if (separator == std::string_view::npos) break;
    segment_start = separator + 1;
  }
  return true;
}

std::vector<std::uint8_t> ApkAssetService::read_asset(
    std::string_view relative_asset_path, std::uint32_t max_bytes) const {
  if (!valid_asset_path(relative_asset_path)) {
    throw AssetError("invalid or rooted Android APK asset path");
  }
  if (max_bytes == 0) throw AssetError("APK asset read limit must be nonzero");
  const std::string entry_name = "assets/" + std::string(relative_asset_path);
  try {
    return apk::extract_apk_entry(apk_path_, entry_name, max_bytes);
  } catch (const std::exception& error) {
    throw AssetError(std::string("could not read APK asset '") + entry_name + "': " + error.what());
  }
}

}  // namespace atl::android
