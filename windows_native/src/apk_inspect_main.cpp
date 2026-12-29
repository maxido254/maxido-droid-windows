#include "atl/apk_inspector.h"

#include <iostream>

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "Usage: apk-inspect <file.apk>\n";
    return 2;
  }
  try {
    const auto apk = atl::apk::inspect_apk(argv[1]);
    std::cout << "Package: " << apk.package_name << '\n';
    std::cout << "APK size: " << apk.apk_size << " bytes\n";
    std::cout << "ZIP entries: " << apk.archive_entries << '\n';
    std::cout << "DEX files: " << apk.dex_files.size() << '\n';
    for (const auto& dex : apk.dex_files) std::cout << "  " << dex << '\n';
    std::cout << "Min SDK: " << (apk.min_sdk ? std::to_string(*apk.min_sdk) : "unknown") << '\n';
    std::cout << "Target SDK: " << (apk.target_sdk ? std::to_string(*apk.target_sdk) : "unknown") << '\n';
    std::cout << "Launcher activities:\n";
    for (const auto& activity : apk.launchable_activities) std::cout << "  " << activity << '\n';
    std::cout << "Native libraries:\n";
    for (const auto& [abi, libraries] : apk.native_libraries) {
      std::cout << "  " << abi << ": " << libraries.size() << '\n';
      for (const auto& library : libraries) std::cout << "    " << library << '\n';
    }
    std::cout << "Permissions: " << apk.permissions.size() << '\n';
    for (const auto& permission : apk.permissions) std::cout << "  " << permission << '\n';
    std::cout << "Execution: unavailable (ART/Android framework is not yet integrated).\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "APK inspection failed: " << error.what() << '\n';
    return 1;
  }
}
