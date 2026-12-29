#include "atl/apk_inspector.h"
#include "atl/package_manager.h"

#include <iostream>
#include <optional>
#include <string>

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "Usage:\n"
              << "  apk-package install <file.apk> <install-root>\n"
              << "  apk-package uninstall <package.name> <install-root>\n"
              << "  apk-package list <install-root>\n"
              << "  apk-package resolve <install-root> [package.name]\n";
    return 2;
  }
  try {
    const std::string command = argv[1];
    if (command == "install" && argc == 4) {
      atl::android::PackageManagerService manager(argv[3]);
      const auto result = manager.install(argv[2]);
      std::cout << "Staged package: " << result.info.package_name << '\n'
                << "APK: " << result.base_apk.string() << '\n'
                << "Data directory: " << result.data_directory.string() << '\n'
                << "Launcher activities: " << result.info.launchable_activities.size() << '\n'
                << "NOTE: package catalogue registration is host-side only; ART and Android framework are not integrated.\n";
      return 0;
    }
    if (command == "uninstall" && argc == 4) {
      atl::android::PackageManagerService manager(argv[3]);
      const bool removed = manager.uninstall(argv[2]);
      std::cout << (removed ? "Removed staged package: " : "Package was not staged: ") << argv[2] << '\n';
      return removed ? 0 : 1;
    }
    if (command == "list" && argc == 3) {
      atl::android::PackageManagerService manager(argv[2]);
      const auto packages = manager.installed_packages();
      for (const auto& package : packages) {
        std::cout << package.info.package_name << "  "
                  << (package.info.version_name.empty() ? "(version unknown)" : package.info.version_name)
                  << "  launchers=" << package.info.launchable_activities.size() << '\n';
      }
      std::cout << "Installed staged packages: " << packages.size() << '\n';
      return 0;
    }
    if (command == "resolve" && (argc == 3 || argc == 4)) {
      atl::android::PackageManagerService manager(argv[2]);
      const std::optional<std::string> package = argc == 4
          ? std::optional<std::string>(argv[3]) : std::nullopt;
      const auto targets = manager.resolve_launcher(package);
      for (const auto& target : targets) {
        std::cout << target.package_name << '/' << target.activity_name;
        if (!target.label.empty()) std::cout << "  [" << target.label << ']';
        std::cout << '\n';
      }
      std::cout << "Launcher activities found: " << targets.size() << '\n';
      return targets.empty() ? 1 : 0;
    }
    std::cerr << "Invalid arguments. Run apk-package without arguments for usage.\n";
    return 2;
  } catch (const std::exception& error) {
    std::cerr << "Package operation failed: " << error.what() << '\n';
    return 1;
  }
}
