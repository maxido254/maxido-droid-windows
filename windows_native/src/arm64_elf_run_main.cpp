#include "atl/blood_translation_backend.h"
#include "atl/arm64_x64_jit.h"
#include "atl/elf_loader.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) throw std::runtime_error("cannot open ELF file: " + path.string());
  stream.seekg(0, std::ios::end);
  const auto length = stream.tellg();
  if (length <= 0 || static_cast<std::uint64_t>(length) > 512ULL * 1024ULL * 1024ULL) {
    throw std::runtime_error("ELF file is empty or exceeds the 512 MiB input limit");
  }
  stream.seekg(0, std::ios::beg);
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
  if (!stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
    throw std::runtime_error("failed to read complete ELF file");
  }
  return bytes;
}
}

int main(int argc, char** argv) {
  if (argc < 3 || argc > 4) {
    std::cerr << "Usage: arm64-elf-run <AArch64-ELF-ET_DYN> (<atl_blood_runtime.dll>|--jit) [instruction-budget]\n"
              << "Runs a mapped AArch64 ELF entry point through Blood or the native Windows x64 JIT.\n"
              << "Use --jit as the second argument for the native x64 JIT. SVC/BRK stop at the host boundary; Android syscalls are not dispatched.\n";
    return 2;
  }
  try {
    std::uint64_t budget = 1000000;
    if (argc == 4) {
      std::size_t parsed = 0;
      budget = std::stoull(argv[3], &parsed, 10);
      if (parsed != std::string(argv[3]).size() || budget == 0) {
        throw std::invalid_argument("instruction budget must be a positive integer");
      }
    }

    atl::elf::LoadOptions options;
    options.guest_base = 0x10000000ULL;
    auto image = atl::elf::load_elf64_image(read_file(argv[1]), options);
    if (image.abi != atl::elf::Abi::arm64) {
      throw std::runtime_error("ELF machine is not AArch64");
    }
    if (image.entry_point == 0) {
      throw std::runtime_error("ELF has no entry point; a shared library must be loaded by an Android linker/JNI loader");
    }
    if (!image.unresolved_symbols.empty()) {
      throw std::runtime_error("ELF has unresolved dynamic symbols; Android linker namespace/dependency resolution is not available");
    }

    constexpr std::uint64_t kStackBytes = 8ULL * 1024ULL * 1024ULL;
    if (image.memory.size() > std::numeric_limits<std::size_t>::max() - kStackBytes) {
      throw std::runtime_error("ELF plus guest stack exceeds host addressable memory");
    }
    image.memory.resize(image.memory.size() + static_cast<std::size_t>(kStackBytes), 0);
    const auto guest_end = image.guest_base + image.memory.size();
    if (guest_end < image.guest_base) throw std::runtime_error("guest address space overflow");

    atl::arm64::CpuState cpu{};
    cpu.pc = image.entry_point;
    cpu.sp = (guest_end - 16ULL) & ~15ULL;

    std::cout << "AArch64 ELF mapped: " << image.memory.size() << " bytes, entry=0x"
              << std::hex << cpu.pc << ", stack=0x" << cpu.sp << std::dec << "\n";
    if (std::string(argv[2]) == "--jit") {
      atl::arm64::X64Jit jit;
      const auto result = jit.run(cpu, image.memory, image.guest_base, budget);
      std::cout << "x64 JIT retired " << result.instructions << " instructions; halted="
                << (result.halted ? "yes" : "no") << "; compiled blocks="
                << jit.compiled_blocks() << "; translated instructions="
                << jit.translated_instructions() << "; reason=" << result.stop_reason << "\n";
      return result.halted ? 0 : 3;
    }
    atl::blood::TranslationBackend backend;
    backend.load(std::filesystem::path(argv[2]));
    const auto result = backend.run(cpu, image.memory, image.guest_base, budget);
    std::cout << "Blood retired " << result.instructions << " instructions; halted="
              << (result.halted ? "yes" : "no") << "; reason=" << result.stop_reason << "\n";
    return result.halted ? 0 : 3;
  } catch (const std::exception& error) {
    std::cerr << "AArch64 ELF execution failed: " << error.what() << "\n";
    return 1;
  }
}
