#include "atl/runtime_loader.h"

#include <array>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

namespace atl::runtime {
namespace {

class NativeModule final {
 public:
  NativeModule() = default;
  ~NativeModule() { close(); }
  NativeModule(const NativeModule&) = delete;
  NativeModule& operator=(const NativeModule&) = delete;
  NativeModule(NativeModule&& other) noexcept { handle_ = std::exchange(other.handle_, nullptr); }
  NativeModule& operator=(NativeModule&& other) noexcept {
    if (this != &other) { close(); handle_ = std::exchange(other.handle_, nullptr); }
    return *this;
  }
  void open(const std::filesystem::path& path) {
    close();
#ifdef _WIN32
    handle_ = reinterpret_cast<void*>(LoadLibraryExW(path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS));
    if (handle_ == nullptr) {
      throw RuntimeLoadError("LoadLibraryExW failed for runtime module (Win32 error " +
                             std::to_string(GetLastError()) + ")");
    }
#else
    handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle_ == nullptr) {
      const char* error = dlerror();
      throw RuntimeLoadError(std::string("dlopen failed for runtime module: ") +
                             (error == nullptr ? "unknown error" : error));
    }
#endif
  }
  void* symbol(const char* name) const noexcept {
    if (handle_ == nullptr || name == nullptr) return nullptr;
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(handle_), name));
#else
    return dlsym(handle_, name);
#endif
  }
  void close() noexcept {
    if (handle_ == nullptr) return;
#ifdef _WIN32
    FreeLibrary(reinterpret_cast<HMODULE>(handle_));
#else
    dlclose(handle_);
#endif
    handle_ = nullptr;
  }
  [[nodiscard]] bool opened() const noexcept { return handle_ != nullptr; }
 private:
  void* handle_ = nullptr;
};

void check_status(AtlArtStatus status, const char* operation, std::array<char, 1024>& error) {
  if (status == 0) return;
  error[error.size() - 1] = '\0';
  std::string message(operation);
  message += " failed (ART status ";
  message += std::to_string(status);
  message += ")";
  if (error[0] != '\0') { message += ": "; message += error.data(); }
  throw RuntimeLoadError(message);
}

}  // namespace

struct ArtRuntimeHost::Impl {
  NativeModule module;
  const AtlArtBridgeV1* bridge = nullptr;
  std::filesystem::path path;
  bool initialized = false;
};

ArtRuntimeHost::~ArtRuntimeHost() { shutdown(); delete impl_; }
ArtRuntimeHost::ArtRuntimeHost(ArtRuntimeHost&& other) noexcept : impl_(std::exchange(other.impl_, nullptr)) {}
ArtRuntimeHost& ArtRuntimeHost::operator=(ArtRuntimeHost&& other) noexcept {
  if (this != &other) { shutdown(); delete impl_; impl_ = std::exchange(other.impl_, nullptr); }
  return *this;
}

void ArtRuntimeHost::load(const std::filesystem::path& runtime_module,
                          const AtlArtHostApiV1& host_api,
                          const std::filesystem::path& runtime_root) {
  shutdown();
  delete impl_;
  impl_ = nullptr;
  impl_ = new Impl{};
  try {
    if (runtime_module.empty() || runtime_root.empty()) {
      throw RuntimeLoadError("runtime module and runtime root must be specified");
    }
    if (host_api.abi_version != ATL_ART_BRIDGE_ABI_VERSION ||
        host_api.struct_size < sizeof(AtlArtHostApiV1)) {
      throw RuntimeLoadError("host API table does not satisfy ART bridge ABI v1");
    }
    impl_->module.open(runtime_module);
    const auto get_api = reinterpret_cast<AtlGetArtBridgeV1Fn>(
        impl_->module.symbol("AtlGetArtBridgeV1"));
    if (get_api == nullptr) throw RuntimeLoadError("runtime module does not export AtlGetArtBridgeV1");
    impl_->bridge = get_api(ATL_ART_BRIDGE_ABI_VERSION);
    const char* reason = nullptr;
    if (!validate_art_bridge(impl_->bridge, &reason)) {
      throw RuntimeLoadError(reason == nullptr ? "invalid ART bridge" : reason);
    }
    std::array<char, 1024> error{};
    const auto root_utf8 = runtime_root.u8string();
    const std::string root(reinterpret_cast<const char*>(root_utf8.data()), root_utf8.size());
    const auto status = impl_->bridge->initialize(&host_api, root.c_str(), error.data(), error.size());
    check_status(status, "ART initialize", error);
    impl_->initialized = true;
    impl_->path = runtime_module;
  } catch (...) {
    shutdown();
    delete impl_;
    impl_ = nullptr;
    throw;
  }
}

void ArtRuntimeHost::start_app(const AtlArtLaunchRequestV1& request) {
  if (!loaded()) throw RuntimeLoadError("ART runtime is not loaded");
  if (request.struct_size < sizeof(AtlArtLaunchRequestV1) ||
      request.apk_path_utf8 == nullptr || request.package_name_utf8 == nullptr ||
      request.activity_name_utf8 == nullptr || request.app_data_directory_utf8 == nullptr) {
    throw RuntimeLoadError("invalid ART launch request");
  }
  std::array<char, 1024> error{};
  check_status(impl_->bridge->start_app(&request, error.data(), error.size()), "ART start_app", error);
}

void ArtRuntimeHost::stop_app(const std::string& package_name) {
  if (!loaded()) throw RuntimeLoadError("ART runtime is not loaded");
  std::array<char, 1024> error{};
  check_status(impl_->bridge->stop_app(package_name.c_str(), error.data(), error.size()), "ART stop_app", error);
}

void ArtRuntimeHost::shutdown() noexcept {
  if (impl_ == nullptr) return;
  if (impl_->initialized && impl_->bridge != nullptr && impl_->bridge->shutdown != nullptr) {
    impl_->bridge->shutdown();
  }
  impl_->initialized = false;
  impl_->bridge = nullptr;
  impl_->module.close();
  impl_->path.clear();
}

bool ArtRuntimeHost::loaded() const noexcept { return impl_ != nullptr && impl_->initialized && impl_->bridge != nullptr; }
const std::filesystem::path& ArtRuntimeHost::module_path() const noexcept {
  static const std::filesystem::path empty;
  return impl_ == nullptr ? empty : impl_->path;
}

}  // namespace atl::runtime
