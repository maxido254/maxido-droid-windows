#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

namespace atl::arm64 {

class CpuError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct CpuState {
  std::uint64_t x[31]{};
  std::uint64_t sp = 0;
  std::uint64_t pc = 0;
  bool n = false;
  bool z = false;
  bool c = false;
  bool v = false;
  bool halted = false;
  std::uint64_t instructions_executed = 0;
};

struct RunResult {
  std::uint64_t instructions = 0;
  bool halted = false;
  std::string stop_reason;
};

// Small, deterministic AArch64 interpreter used to validate the guest ABI and
// execute simple boot/test stubs. It is not a complete ARM64 translator: SIMD,
// FP, atomics, exceptions, system registers, TLS, SVE and most instruction
// classes are deliberately rejected. It executes guest instructions from a
// caller-supplied guest memory span and never casts guest code to a host pointer.
class Interpreter final {
 public:
  Interpreter(std::uint64_t memory_base, std::span<std::uint8_t> memory);
  [[nodiscard]] CpuState& state() noexcept { return state_; }
  [[nodiscard]] const CpuState& state() const noexcept { return state_; }
  [[nodiscard]] RunResult run(std::uint64_t instruction_budget);
  void step();

 private:
  [[nodiscard]] std::uint32_t fetch32(std::uint64_t address) const;
  [[nodiscard]] std::uint64_t read_memory(std::uint64_t address, unsigned bytes) const;
  void write_memory(std::uint64_t address, std::uint64_t value, unsigned bytes);
  [[nodiscard]] std::uint64_t reg(unsigned index, bool sp_allowed = false) const;
  void set_reg(unsigned index, std::uint64_t value, bool sp_allowed = false);
  [[nodiscard]] std::size_t offset_of(std::uint64_t address, std::size_t bytes) const;

  std::uint64_t memory_base_;
  std::span<std::uint8_t> memory_;
  CpuState state_{};
};

}  // namespace atl::arm64
