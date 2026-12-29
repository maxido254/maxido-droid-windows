#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace atl::apk {

class ApkError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct ApkSummary {
  std::string package_name;
  std::string application_label;
  std::vector<std::string> launchable_activities;
  std::vector<std::string> dex_files;
  std::map<std::string, std::vector<std::string>> native_libraries;
  std::vector<std::string> permissions;
  std::optional<std::uint32_t> min_sdk;
  std::optional<std::uint32_t> target_sdk;
  std::optional<std::uint32_t> version_code;
  std::string version_name;
  std::uint32_t archive_entries = 0;
  std::uint64_t apk_size = 0;

  [[nodiscard]] bool has_native_code() const noexcept { return !native_libraries.empty(); }
};

// Reads and validates an APK ZIP central directory, checks DEX magic values,
// decompresses AndroidManifest.xml, and extracts package/launcher/SDK/ABI data.
// It does not execute code and does not claim Android runtime compatibility.
[[nodiscard]] ApkSummary inspect_apk(const std::filesystem::path& path);
// Extracts one validated APK ZIP entry with the same ZIP/CRC/bounds checks used
// by the manifest reader. The returned bytes are not written to disk.
[[nodiscard]] std::vector<std::uint8_t> extract_apk_entry(
    const std::filesystem::path& apk_path, const std::string& entry_name,
    std::uint32_t max_bytes = 512U * 1024U * 1024U);

// Safely stage an APK into <install_root>/<package>/base.apk and create an
// app-private data directory plus package.ini. This is package staging only;
// it does not register Android PackageManager state or execute application code.
struct StagedPackage {
  ApkSummary summary;
  std::filesystem::path install_directory;
  std::filesystem::path apk_path;
  std::filesystem::path data_directory;
};
[[nodiscard]] StagedPackage stage_apk(const std::filesystem::path& apk_path,
                                      const std::filesystem::path& install_root);
[[nodiscard]] bool uninstall_staged_package(const std::string& package_name,
                                             const std::filesystem::path& install_root);

}  // namespace atl::apk
