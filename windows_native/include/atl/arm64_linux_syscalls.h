#pragma once

#include "atl/arm64_interpreter.h"

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace atl::arm64 {

struct LinuxSyscallResult {
  bool exit_requested = false;
  int exit_code = 0;
};

struct LinuxSyscallMemoryLayout {
  std::uint64_t heap_begin = 0;
  std::uint64_t heap_end = 0;
  std::uint64_t mmap_begin = 0;
  std::uint64_t mmap_end = 0;
};

// Deliberately small Linux/AArch64 syscall bridge for diagnostic guest programs.
// This maps selected guest calls onto host Windows services; it is not Android
// Bionic, a Linux kernel, a process sandbox, or a complete syscall ABI.
class LinuxSyscallDispatcher final {
 public:
  using WriteSink = std::function<std::int64_t(int, std::span<const std::uint8_t>)>;

  explicit LinuxSyscallDispatcher(WriteSink write_sink = {},
                                  LinuxSyscallMemoryLayout memory_layout = {});
  [[nodiscard]] LinuxSyscallResult dispatch(CpuState& cpu,
                                             std::span<std::uint8_t> guest_memory,
                                             std::uint64_t guest_base);

 private:
  struct Mapping {
    std::uint64_t address = 0;
    std::uint64_t size = 0;
    bool active = false;
  };

  WriteSink write_sink_;
  LinuxSyscallMemoryLayout memory_layout_{};
  std::uint64_t current_brk_ = 0;
  std::uint64_t next_mmap_ = 0;
  std::vector<Mapping> mappings_;
};

}  // namespace atl::arm64
