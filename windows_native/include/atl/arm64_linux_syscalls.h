#pragma once

#include "atl/arm64_interpreter.h"

#include <cstdint>
#include <functional>
#include <span>

namespace atl::arm64 {

struct LinuxSyscallResult {
  bool exit_requested = false;
  int exit_code = 0;
};

// Deliberately small Linux/AArch64 syscall bridge for diagnostic guest programs.
// This maps selected guest calls onto host Windows services; it is not Android
// Bionic, a Linux kernel, a process sandbox, or a complete syscall ABI.
class LinuxSyscallDispatcher final {
 public:
  using WriteSink = std::function<std::int64_t(int, std::span<const std::uint8_t>)>;

  explicit LinuxSyscallDispatcher(WriteSink write_sink = {});
  [[nodiscard]] LinuxSyscallResult dispatch(CpuState& cpu,
                                             std::span<std::uint8_t> guest_memory,
                                             std::uint64_t guest_base) const;

 private:
  WriteSink write_sink_;
};

}  // namespace atl::arm64
