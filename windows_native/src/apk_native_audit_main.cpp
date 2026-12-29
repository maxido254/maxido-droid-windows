#include "atl/apk_inspector.h"
#include "atl/elf_inspector.h"

#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "Usage: apk-native-audit <application.apk>\n";
    return 2;
  }
  try {
    const std::filesystem::path path(argv[1]);
    const auto apk = atl::apk::inspect_apk(path);
    std::map<std::string, atl::elf::ElfInfo> by_soname;
    std::map<std::string, std::string> soname_paths;
    std::set<std::string> needed_names;
    std::size_t inspected = 0;
    std::size_t abi_mismatches = 0;
    std::cout << "Package: " << apk.package_name << "\nNative library audit:\n";
    for (const auto& [folder_abi, libraries] : apk.native_libraries) {
      for (const auto& file : libraries) {
        const std::string entry = "lib/" + folder_abi + "/" + file;
        try {
          const auto bytes = atl::apk::extract_apk_entry(path, entry);
          const auto info = atl::elf::inspect_elf_bytes(bytes);
          ++inspected;
          const std::string detected(atl::elf::abi_name(info.abi));
          const bool match = detected == folder_abi;
          if (!match) ++abi_mismatches;
          std::cout << "\n" << entry << "\n"
                    << "  ELF: " << static_cast<unsigned>(info.bitness) << "-bit, machine=" << info.machine << "\n"
                    << "  ABI folder: " << folder_abi << ", detected: " << detected
                    << (match ? " [match]\n" : " [MISMATCH]\n")
                    << "  SONAME: " << (info.soname.empty() ? "(none)" : info.soname) << "\n";
          if (!info.soname.empty()) {
            by_soname[info.soname] = info;
            soname_paths[info.soname] = entry;
          }
          for (const auto& needed : info.needed_libraries) {
            needed_names.insert(needed);
            std::cout << "  DT_NEEDED: " << needed << "\n";
          }
        } catch (const std::exception& error) {
          std::cerr << "\n" << entry << "\n  INVALID/UNSUPPORTED ELF: " << error.what() << "\n";
          ++abi_mismatches;
        }
      }
    }
    std::set<std::string> bundled;
    for (const auto& [soname, info] : by_soname) { (void)info; bundled.insert(soname); }
    std::cout << "\nSummary: inspected " << inspected << " ELF libraries; ABI/ELF errors="
              << abi_mismatches << ".\n";
    std::cout << "Bundled SONAMEs: " << bundled.size() << "\n";
    std::cout << "Dependencies not bundled inside this APK (may be Android system libraries):\n";
    for (const auto& needed : needed_names) {
      if (!bundled.contains(needed)) std::cout << "  " << needed << "\n";
    }
    std::cout << "This is static metadata inspection only. It does not resolve Android linker namespaces,\n"
                 "apply relocations, load ELF objects, provide JNI, translate ARM code or execute the APK.\n";
    return abi_mismatches == 0 ? 0 : 1;
  } catch (const std::exception& error) {
    std::cerr << "APK native-library audit failed: " << error.what() << '\n';
    return 1;
  }
}
