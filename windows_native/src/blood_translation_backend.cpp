#include "atl/blood_translation_backend.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <array>
#include <sstream>
#include <utility>

namespace atl::blood {
namespace {
void* open_module(const std::filesystem::path& path) {
#ifdef _WIN32
  return reinterpret_cast<void*>(LoadLibraryExW(path.c_str(), nullptr,
      LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS));
#else
  return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}
void close_module(void* module) noexcept {
  if (!module) return;
#ifdef _WIN32
  FreeLibrary(reinterpret_cast<HMODULE>(module));
#else
  dlclose(module);
#endif
}
void* find_symbol(void* module, const char* name) {
#ifdef _WIN32
  return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(module), name));
#else
  return dlsym(module, name);
#endif
}
}  // namespace

TranslationBackend::~TranslationBackend() { unload(); }

TranslationBackend::TranslationBackend(TranslationBackend&& other) noexcept
    : module_(std::exchange(other.module_, nullptr)),
      version_(std::exchange(other.version_, nullptr)),
      step_(std::exchange(other.step_, nullptr)),
      run_(std::exchange(other.run_, nullptr)) {}

TranslationBackend& TranslationBackend::operator=(TranslationBackend&& other) noexcept {
  if (this != &other) {
    unload();
    module_ = std::exchange(other.module_, nullptr);
    version_ = std::exchange(other.version_, nullptr);
    step_ = std::exchange(other.step_, nullptr);
    run_ = std::exchange(other.run_, nullptr);
  }
  return *this;
}

void TranslationBackend::load(const std::filesystem::path& module_path) {
  unload();
  module_ = open_module(module_path);
  if (!module_) throw BackendError("could not load Blood translation runtime module");

  version_ = reinterpret_cast<VersionFn>(find_symbol(module_, "atl_blood_arm64_abi_version"));
  step_ = reinterpret_cast<StepFn>(find_symbol(module_, "atl_blood_arm64_step"));
  run_ = reinterpret_cast<RunFn>(find_symbol(module_, "atl_blood_arm64_run"));
  if (!version_ || !step_ || !run_) {
    unload();
    throw BackendError("Blood translation runtime is missing a required C ABI export");
  }
  if (version_() != kAbiVersion) {
    unload();
    throw BackendError("Blood translation runtime ABI version mismatch");
  }
}

void TranslationBackend::unload() noexcept {
  close_module(module_);
  module_ = nullptr;
  version_ = nullptr;
  step_ = nullptr;
  run_ = nullptr;
}

bool TranslationBackend::loaded() const noexcept {
  return module_ && version_ && step_ && run_;
}

std::uint32_t TranslationBackend::abi_version() const {
  if (!loaded()) throw BackendError("Blood translation runtime is not loaded");
  return version_();
}

std::int32_t TranslationBackend::step(std::span<std::uint8_t> state,
                                      std::span<std::uint8_t> guest_memory,
                                      std::uint64_t guest_base) const {
  if (!loaded()) throw BackendError("Blood translation runtime is not loaded");
  if (state.size() < kGuestStateBytes || guest_memory.empty())
    throw BackendError("invalid guest state or memory span");
  return step_(state.data(), state.size(), guest_memory.data(), guest_memory.size(), guest_base);
}

std::int64_t TranslationBackend::run(std::span<std::uint8_t> state,
                                     std::span<std::uint8_t> guest_memory,
                                     std::uint64_t guest_base,
                                     std::uint64_t instruction_budget) const {
  if (!loaded()) throw BackendError("Blood translation runtime is not loaded");
  if (state.size() < kGuestStateBytes || guest_memory.empty())
    throw BackendError("invalid guest state or memory span");
  return run_(state.data(), state.size(), guest_memory.data(), guest_memory.size(),
              guest_base, instruction_budget);
}

arm64::RunResult TranslationBackend::run(arm64::CpuState& cpu,
                                         std::span<std::uint8_t> guest_memory,
                                         std::uint64_t guest_base,
                                         std::uint64_t instruction_budget) const {
  std::array<std::uint8_t, kGuestStateBytes> wire{};
  const auto write64 = [&wire](std::size_t offset, std::uint64_t value) {
    for (unsigned i = 0; i < 8; ++i)
      wire[offset + i] = static_cast<std::uint8_t>(value >> (i * 8));
  };
  const auto read64 = [&wire](std::size_t offset) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i)
      value |= static_cast<std::uint64_t>(wire[offset + i]) << (i * 8);
    return value;
  };
  for (std::size_t i = 0; i < 31; ++i) write64(i * 8, cpu.x[i]);
  write64(248, cpu.sp);
  write64(256, cpu.pc);
  std::uint32_t nzcv = (cpu.n ? 0x80000000u : 0u) |
                       (cpu.z ? 0x40000000u : 0u) |
                       (cpu.c ? 0x20000000u : 0u) |
                       (cpu.v ? 0x10000000u : 0u);
  for (unsigned i = 0; i < 4; ++i)
    wire[264 + i] = static_cast<std::uint8_t>(nzcv >> (i * 8));
  for (unsigned i = 0; i < 4; ++i)
    wire[268 + i] = static_cast<std::uint8_t>((cpu.halted ? 1u : 0u) >> (i * 8));
  write64(272, cpu.instructions_executed);

  const auto retired = run(std::span<std::uint8_t>(wire), guest_memory,
                           guest_base, instruction_budget);
  if (retired < 0) {
    switch (retired) {
      case -1: throw BackendError("Blood ARM64 backend rejected the CPU state or guest memory");
      case -2: throw BackendError("Blood ARM64 backend detected an out-of-range guest memory access");
      case -3: {
        const auto pc = read64(256);
        const auto read_instruction = [&](std::uint64_t address, std::uint32_t& value) {
          if (address < guest_base) return false;
          const auto offset = address - guest_base;
          if (offset > guest_memory.size() || guest_memory.size() - static_cast<std::size_t>(offset) < 4)
            return false;
          const auto at = static_cast<std::size_t>(offset);
          value = static_cast<std::uint32_t>(guest_memory[at]) |
                  (static_cast<std::uint32_t>(guest_memory[at + 1]) << 8) |
                  (static_cast<std::uint32_t>(guest_memory[at + 2]) << 16) |
                  (static_cast<std::uint32_t>(guest_memory[at + 3]) << 24);
          return true;
        };
        std::uint32_t current = 0, previous = 0;
        std::ostringstream detail;
        detail << "Blood ARM64 backend encountered an unsupported AArch64 instruction at PC=0x"
               << std::hex << pc;
        if (read_instruction(pc, current))
          detail << " current=0x" << current;
        if (pc >= 4 && read_instruction(pc - 4, previous))
          detail << " previous=0x" << previous;
        throw BackendError(detail.str());
      }
      case -4: throw BackendError("Blood ARM64 backend exhausted its instruction budget");
      default: throw BackendError("Blood ARM64 backend returned an unknown execution status");
    }
  }

  for (std::size_t i = 0; i < 31; ++i) cpu.x[i] = read64(i * 8);
  cpu.sp = read64(248);
  cpu.pc = read64(256);
  std::uint32_t flags = 0;
  for (unsigned i = 0; i < 4; ++i)
    flags |= static_cast<std::uint32_t>(wire[264 + i]) << (i * 8);
  cpu.n = (flags & 0x80000000u) != 0;
  cpu.z = (flags & 0x40000000u) != 0;
  cpu.c = (flags & 0x20000000u) != 0;
  cpu.v = (flags & 0x10000000u) != 0;
  cpu.halted = wire[268] != 0;
  cpu.instructions_executed = read64(272);
  return arm64::RunResult{static_cast<std::uint64_t>(retired), cpu.halted,
                          cpu.halted ? "SVC host syscall boundary" : "execution complete"};
}

}  // namespace atl::blood
