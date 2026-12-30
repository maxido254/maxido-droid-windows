#include "atl/blood_translation_backend.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <utility>

namespace atl::blood {
namespace {
void* open_module(const std::filesystem::path& path) {
#ifdef _WIN32
  return reinterpret_cast<void*>(LoadLibraryW(path.c_str()));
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

}  // namespace atl::blood
