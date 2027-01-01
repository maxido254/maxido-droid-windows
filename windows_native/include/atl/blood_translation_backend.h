#pragma once

#include <cstddef>
#include <cstdint>
#include "atl/arm64_interpreter.h"

#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>

namespace atl::blood {

inline constexpr std::uint32_t kAbiVersion = 1;
inline constexpr std::size_t kGuestStateBytes = 280;

class BackendError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

class TranslationBackend {
 public:
  TranslationBackend() = default;
  ~TranslationBackend();
  TranslationBackend(const TranslationBackend&) = delete;
  TranslationBackend& operator=(const TranslationBackend&) = delete;
  TranslationBackend(TranslationBackend&& other) noexcept;
  TranslationBackend& operator=(TranslationBackend&& other) noexcept;

  void load(const std::filesystem::path& module_path);
  void unload() noexcept;
  [[nodiscard]] bool loaded() const noexcept;
  [[nodiscard]] std::uint32_t abi_version() const;

  std::int32_t step(std::span<std::uint8_t> state,
                    std::span<std::uint8_t> guest_memory,
                    std::uint64_t guest_base) const;
  std::int64_t run(std::span<std::uint8_t> state,
                   std::span<std::uint8_t> guest_memory,
                   std::uint64_t guest_base,
                   std::uint64_t instruction_budget) const;
  arm64::RunResult run(arm64::CpuState& state,
                       std::span<std::uint8_t> guest_memory,
                       std::uint64_t guest_base,
                       std::uint64_t instruction_budget) const;

 private:
  using VersionFn = std::uint32_t (*)();
  using StepFn = std::int32_t (*)(std::uint8_t*, std::size_t,
                                  std::uint8_t*, std::size_t, std::uint64_t);
  using RunFn = std::int64_t (*)(std::uint8_t*, std::size_t,
                                 std::uint8_t*, std::size_t, std::uint64_t,
                                 std::uint64_t);

  void* module_ = nullptr;
  VersionFn version_ = nullptr;
  StepFn step_ = nullptr;
  RunFn run_ = nullptr;
};

}  // namespace atl::blood
