#include "atl/native_library_service.h"
#include "atl/apk_inspector.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace {
bool parse_abi(const std::string& value, atl::elf::Abi& out) {
  if (value == "arm64-v8a") out = atl::elf::Abi::arm64;
  else if (value == "armeabi-v7a") out = atl::elf::Abi::arm32;
  else if (value == "x86_64") out = atl::elf::Abi::x86_64;
  else if (value == "x86") out = atl::elf::Abi::x86;
  else return false;
  return true;
}
}

int main(int argc, char** argv) {
  if (argc < 4) {
    std::cerr << "Usage: apk-native-install <application.apk> <sandbox-root> <preferred-abi> [<fallback-abi> ...]\n"
              << "ABIs: arm64-v8a armeabi-v7a x86_64 x86\n";
    return 2;
  }
  try {
    std::vector<atl::elf::Abi> preference;
    for (int i = 3; i < argc; ++i) {
      atl::elf::Abi abi = atl::elf::Abi::unknown;
      if (!parse_abi(argv[i], abi)) throw std::runtime_error("unsupported ABI name: " + std::string(argv[i]));
      if (std::find(preference.begin(), preference.end(), abi) != preference.end()) {
        throw std::runtime_error("duplicate ABI in preference list: " + std::string(argv[i]));
      }
      preference.push_back(abi);
    }
    const auto apk = atl::apk::inspect_apk(argv[1]);
    atl::android::AppSandbox sandbox(argv[2], apk.package_name);
    const auto result = atl::android::NativeLibraryService::install_from_apk(argv[1], sandbox, preference);
    std::cout << "Prepared " << result.libraries.size() << " native libraries for "
              << apk.package_name << " (" << atl::elf::abi_name(result.selected_abi) << ")\n";
    for (const auto& library : result.libraries) {
      std::cout << "  " << library.file_name << " -> " << library.installed_path.string()
                << " (SONAME " << library.soname << ")\n";
    }
    if (!result.external_dependencies.empty()) {
      std::cout << "Dependencies requiring Android runtime/system resolution:\n";
      for (const auto& dependency : result.external_dependencies) std::cout << "  " << dependency << '\n';
    }
    std::cout << "NOTE: extraction and ABI validation only; libraries are not mapped, relocated or executed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "Native library preparation failed: " << error.what() << '\n';
    return 1;
  }
}
