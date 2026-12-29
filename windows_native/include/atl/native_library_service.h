#pragma once

#include "atl/android_services.h"
#include "atl/elf_inspector.h"

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace atl::android {

class NativeLibraryError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct InstalledNativeLibrary {
  std::string file_name;
  std::string soname;
  std::vector<std::string> needed_libraries;
  std::filesystem::path installed_path;
  std::uint64_t file_size = 0;
};

struct NativeInstallResult {
  elf::Abi selected_abi = elf::Abi::unknown;
  std::vector<InstalledNativeLibrary> libraries;
  // Dependencies not bundled in this APK. Many are expected Android system
  // libraries; this list must be resolved by an Android linker namespace later.
  std::vector<std::string> external_dependencies;
};

// Extracts a single selected ABI from an APK into the app-private sandbox.
// All ELF objects are validated before writes begin; writes are rolled back if
// the transaction fails. This does NOT map ELF, relocate symbols, implement
// Android linker namespaces, load JNI libraries or translate ARM instructions.
class NativeLibraryService final {
 public:
  static constexpr std::uint64_t kMaxLibraryBytes = 128ULL * 1024ULL * 1024ULL;
  static constexpr std::uint64_t kMaxTotalBytes = 512ULL * 1024ULL * 1024ULL;

  [[nodiscard]] static NativeInstallResult install_from_apk(
      const std::filesystem::path& apk_path, AppSandbox& sandbox,
      const std::vector<elf::Abi>& preferred_abis);

  [[nodiscard]] static bool valid_library_file_name(std::string_view name) noexcept;
};

}  // namespace atl::android
