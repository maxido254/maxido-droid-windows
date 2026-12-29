#include "atl/elf_inspector.h"

#include <iostream>

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "Usage: elf-inspect <Android-native-library.so>\n";
    return 2;
  }
  try {
    const auto info = atl::elf::inspect_elf(argv[1]);
    std::cout << "ELF class: " << static_cast<unsigned>(info.bitness) << "-bit\n"
              << "Machine: " << info.machine << "\n"
              << "Android ABI: " << atl::elf::abi_name(info.abi) << "\n"
              << "ELF type: " << info.type << " (ET_DYN shared object)\n"
              << "PT_LOAD segments: " << info.load_segments.size() << "\n"
              << "SONAME: " << (info.soname.empty() ? "(not present)" : info.soname) << "\n"
              << "DT_NEEDED dependencies:\n";
    for (const auto& dependency : info.needed_libraries) std::cout << "  " << dependency << '\n';
    std::cout << "\nInspection only: this tool does not load, relocate or execute ELF libraries.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "ELF inspection failed: " << error.what() << '\n';
    return 1;
  }
}
