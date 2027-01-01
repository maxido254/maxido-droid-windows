#pragma once

#include "atl/arm64_interpreter.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace atl::arm64 {

// Runtime x64 basic-block compiler. Supported instructions are emitted as
// native x86-64 operations; unsupported instructions fall back to the
// reference interpreter. Generated code is private to this instance.
class X64Jit final {
 public:
  explicit X64Jit(std::size_t max_block_instructions = 32);
  ~X64Jit();
  X64Jit(const X64Jit&) = delete;
  X64Jit& operator=(const X64Jit&) = delete;

  [[nodiscard]] RunResult run(CpuState& state,
                              std::span<std::uint8_t> guest_memory,
                              std::uint64_t guest_base,
                              std::uint64_t instruction_budget);
  [[nodiscard]] std::uint64_t compiled_blocks() const noexcept { return compiled_blocks_; }
  [[nodiscard]] std::uint64_t translated_instructions() const noexcept { return translated_instructions_; }

 private:
  struct CodeBlock;
  [[nodiscard]] CodeBlock compile(std::uint64_t pc,
                                  std::span<const std::uint8_t> guest_memory,
                                  std::uint64_t guest_base) const;
  std::size_t max_block_instructions_;
  std::uint64_t compiled_blocks_ = 0;
  std::uint64_t translated_instructions_ = 0;
};

}  // namespace atl::arm64
