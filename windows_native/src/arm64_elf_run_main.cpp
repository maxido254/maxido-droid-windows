#include "atl/blood_translation_backend.h"
#include "atl/arm64_linux_syscalls.h"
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

bool fetch_previous_instruction(const std::vector<std::uint8_t>& memory,
                                std::uint64_t guest_base, std::uint64_t pc,
                                std::uint32_t& instruction) {
  if (pc < 4 || pc - 4 < guest_base) return false;
  const auto offset = pc - 4 - guest_base;
  if (offset > memory.size() || memory.size() - static_cast<std::size_t>(offset) < 4)
    return false;
  const auto pos = static_cast<std::size_t>(offset);
  instruction = static_cast<std::uint32_t>(memory[pos]) |
      (static_cast<std::uint32_t>(memory[pos + 1]) << 8) |
      (static_cast<std::uint32_t>(memory[pos + 2]) << 16) |
      (static_cast<std::uint32_t>(memory[pos + 3]) << 24);
  return true;
}

bool decode_svc(std::uint32_t instruction, std::uint16_t& immediate) {
  if ((instruction & 0xFFE0001FU) != 0xD4000001U) return false;
  immediate = static_cast<std::uint16_t>((instruction >> 5) & 0xffffU);
  return true;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 3 || argc > 5) {
    std::cerr << "Usage: arm64-elf-run <AArch64-ELF-ET_DYN> (<atl_blood_runtime.dll>|--jit) "
                 "[--linux-syscalls] [instruction-budget]\n"
              << "Runs a mapped AArch64 ELF entry point through Blood or the native Windows x64 JIT.\n"
              << "SVC/BRK stop at the host boundary by default. --linux-syscalls enables a small "
                 "diagnostic Linux/AArch64 subset: write, getpid, gettid, clock_gettime, getrandom, "
                 "brk, anonymous/private mmap, exact munmap, exit and exit_group. "
                 "File-backed mappings and page permissions are not implemented. "
                 "This is not Android Bionic or a full Linux kernel.\n";
    return 2;
  }
  try {
    const bool use_jit = std::string(argv[2]) == "--jit";
    const std::filesystem::path blood_path = argv[2];
    bool enable_linux_syscalls = false;
    bool budget_set = false;
    std::uint64_t budget = 1000000;
    for (int i = 3; i < argc; ++i) {
      const std::string argument = argv[i];
      if (argument == "--linux-syscalls") {
        if (enable_linux_syscalls) throw std::invalid_argument("--linux-syscalls was specified more than once");
        enable_linux_syscalls = true;
      } else {
        if (budget_set) throw std::invalid_argument("instruction budget was specified more than once");
        std::size_t parsed = 0;
        budget = std::stoull(argument, &parsed, 10);
        if (parsed != argument.size() || budget == 0)
          throw std::invalid_argument("instruction budget must be a positive integer");
        budget_set = true;
      }
    }

    atl::elf::LoadOptions options;
    options.guest_base = 0x10000000ULL;
    auto image = atl::elf::load_elf64_image(read_file(argv[1]), options);
    if (image.abi != atl::elf::Abi::arm64)
      throw std::runtime_error("ELF machine is not AArch64");
    if (image.entry_point == 0)
      throw std::runtime_error("ELF has no entry point; a shared library must be loaded by an Android linker/JNI loader");
    if (!image.unresolved_symbols.empty())
      throw std::runtime_error("ELF has unresolved dynamic symbols; Android linker namespace/dependency resolution is not available");

    constexpr std::uint64_t kPageSize = 4096ULL;
    constexpr std::uint64_t kHeapBytes = 8ULL * 1024ULL * 1024ULL;
    constexpr std::uint64_t kMmapBytes = 32ULL * 1024ULL * 1024ULL;
    constexpr std::uint64_t kStackBytes = 8ULL * 1024ULL * 1024ULL;
    const auto image_bytes = static_cast<std::uint64_t>(image.memory.size());
    if (image_bytes > std::numeric_limits<std::uint64_t>::max() - (kPageSize - 1))
      throw std::runtime_error("ELF image size overflow");
    const auto heap_offset = (image_bytes + kPageSize - 1) & ~(kPageSize - 1);
    if (heap_offset > std::numeric_limits<std::uint64_t>::max() - kHeapBytes)
      throw std::runtime_error("guest heap reservation overflow");
    const auto mmap_offset = heap_offset + kHeapBytes;
    if (mmap_offset > std::numeric_limits<std::uint64_t>::max() - kMmapBytes)
      throw std::runtime_error("guest mmap reservation overflow");
    const auto stack_offset = mmap_offset + kMmapBytes;
    if (stack_offset > std::numeric_limits<std::uint64_t>::max() - kStackBytes ||
        stack_offset + kStackBytes > std::numeric_limits<std::size_t>::max())
      throw std::runtime_error("guest address reservations exceed host addressable memory");
    image.memory.resize(static_cast<std::size_t>(stack_offset + kStackBytes), 0);
    const auto guest_end = image.guest_base + image.memory.size();
    if (guest_end < image.guest_base) throw std::runtime_error("guest address space overflow");

    const atl::arm64::LinuxSyscallMemoryLayout syscall_layout{
      image.guest_base + heap_offset,
      image.guest_base + mmap_offset,
      image.guest_base + mmap_offset,
      image.guest_base + stack_offset
    };

    atl::arm64::CpuState cpu{};
    cpu.pc = image.entry_point;
    cpu.sp = (guest_end - 16ULL) & ~15ULL;

    std::cout << "AArch64 ELF mapped: " << image.memory.size() << " bytes, entry=0x"
              << std::hex << cpu.pc << ", stack=0x" << cpu.sp << std::dec << "\n";
    if (enable_linux_syscalls)
      std::cout << "Diagnostic Linux/AArch64 syscall subset: enabled\n";

    atl::arm64::X64Jit jit;
    atl::blood::TranslationBackend backend;
    if (!use_jit) backend.load(blood_path);
    atl::arm64::LinuxSyscallDispatcher syscall_dispatcher({}, syscall_layout);

    std::uint64_t total_instructions = 0;
    atl::arm64::RunResult result{};
    bool guest_exit = false;
    int guest_exit_code = 0;
    for (;;) {
      if (total_instructions >= budget) {
        result.halted = false;
        result.stop_reason = "instruction budget exhausted";
        break;
      }

      // A guest SVC returns at this host boundary. Once a supported syscall is
      // serviced, clear the trap bit and resume from the already advanced PC.
      cpu.halted = false;
      const auto remaining = budget - total_instructions;
      result = use_jit
          ? jit.run(cpu, image.memory, image.guest_base, remaining)
          : backend.run(cpu, image.memory, image.guest_base, remaining);
      total_instructions += result.instructions;
      if (!result.halted || !enable_linux_syscalls) break;

      std::uint32_t trapped_instruction = 0;
      std::uint16_t svc_immediate = 0;
      if (!fetch_previous_instruction(image.memory, image.guest_base, cpu.pc, trapped_instruction) ||
          !decode_svc(trapped_instruction, svc_immediate)) {
        // BRK and other host traps retain the original stop-at-boundary behavior.
        break;
      }

      if (svc_immediate != 0) {
        cpu.x[0] = static_cast<std::uint64_t>(-38); // -ENOSYS for non-Linux SVC conventions.
        cpu.halted = false;
        continue;
      }

      const auto syscall_result = syscall_dispatcher.dispatch(cpu, image.memory, image.guest_base);
      if (syscall_result.exit_requested) {
        guest_exit = true;
        guest_exit_code = syscall_result.exit_code;
        result.halted = true;
        result.stop_reason = "guest exit/exit_group syscall";
        break;
      }
      cpu.halted = false;
    }

    std::cout << (use_jit ? "x64 JIT" : "Blood") << " retired " << total_instructions
              << " instructions; halted=" << (result.halted ? "yes" : "no")
              << "; reason=" << result.stop_reason;
    if (use_jit) {
      std::cout << "; compiled blocks=" << jit.compiled_blocks()
                << "; translated instructions=" << jit.translated_instructions();
    }
    std::cout << "\n";
    if (guest_exit) {
      std::cout << "Guest exit status: " << guest_exit_code << "\n";
      return guest_exit_code;
    }
    return result.halted ? 0 : 3;
  } catch (const std::exception& error) {
    std::cerr << "AArch64 ELF execution failed: " << error.what() << "\n";
    return 1;
  }
}
