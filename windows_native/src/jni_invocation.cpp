#include "atl/jni_invocation.h"

#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

namespace atl::jni {
namespace {
class Module final {
 public:
  ~Module() { close(); }
  void open(const std::filesystem::path& path) {
    close();
#ifdef _WIN32
    handle_ = reinterpret_cast<void*>(LoadLibraryExW(path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS));
    if (handle_ == nullptr) throw JniError("cannot load ART module (Win32 error " + std::to_string(GetLastError()) + ")");
#else
    handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle_ == nullptr) {
      const char* e = dlerror();
      throw JniError(std::string("cannot load ART module: ") + (e ? e : "unknown error"));
    }
#endif
  }
  void* get(const char* name) const noexcept {
#ifdef _WIN32
    return handle_ ? reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(handle_), name)) : nullptr;
#else
    return handle_ ? dlsym(handle_, name) : nullptr;
#endif
  }
  void close() noexcept {
    if (!handle_) return;
#ifdef _WIN32
    FreeLibrary(reinterpret_cast<HMODULE>(handle_));
#else
    dlclose(handle_);
#endif
    handle_ = nullptr;
  }
  bool loaded() const noexcept { return handle_ != nullptr; }
 private:
  void* handle_ = nullptr;
};
using CreateVmFn = JInt (ATL_JNI_CALL *)(JavaVM**, JNIEnv**, void*);
using GetCreatedVmsFn = JInt (ATL_JNI_CALL *)(JavaVM**, JSize, JSize*);
}  // namespace

struct JniInvocation::Impl {
  Module module;
  CreateVmFn create_vm = nullptr;
  GetCreatedVmsFn get_created_vms = nullptr;
};

JniInvocation::~JniInvocation() { unload(); delete impl_; }
JniInvocation::JniInvocation(JniInvocation&& other) noexcept : impl_(std::exchange(other.impl_, nullptr)) {}
JniInvocation& JniInvocation::operator=(JniInvocation&& other) noexcept {
  if (this != &other) { unload(); delete impl_; impl_ = std::exchange(other.impl_, nullptr); }
  return *this;
}

void JniInvocation::load(const std::filesystem::path& art_module) {
  unload();
  delete impl_;
  impl_ = nullptr;
  impl_ = new Impl{};
  try {
    impl_->module.open(art_module);
    impl_->create_vm = reinterpret_cast<CreateVmFn>(impl_->module.get("JNI_CreateJavaVM"));
    impl_->get_created_vms = reinterpret_cast<GetCreatedVmsFn>(impl_->module.get("JNI_GetCreatedJavaVMs"));
    if (impl_->create_vm == nullptr || impl_->get_created_vms == nullptr) {
      throw JniError("ART module is missing JNI_CreateJavaVM or JNI_GetCreatedJavaVMs");
    }
  } catch (...) {
    unload(); delete impl_; impl_ = nullptr; throw;
  }
}

bool JniInvocation::loaded() const noexcept { return impl_ && impl_->module.loaded() && impl_->create_vm && impl_->get_created_vms; }
JInt JniInvocation::create_vm(JavaVM** vm, JNIEnv** env, JavaVMInitArgs& args) {
  if (!loaded()) throw JniError("JNI invocation API is not loaded");
  if (vm == nullptr || env == nullptr || args.option_count < 0 ||
      (args.option_count != 0 && args.options == nullptr)) throw JniError("invalid JNI_CreateJavaVM arguments");
  return impl_->create_vm(vm, env, &args);
}
JInt JniInvocation::get_created_vms(JavaVM** vms, JSize capacity, JSize* count) {
  if (!loaded()) throw JniError("JNI invocation API is not loaded");
  if (capacity < 0 || count == nullptr || (capacity != 0 && vms == nullptr)) throw JniError("invalid JNI_GetCreatedJavaVMs arguments");
  return impl_->get_created_vms(vms, capacity, count);
}
void* JniInvocation::symbol(const char* name) const noexcept { return impl_ ? impl_->module.get(name) : nullptr; }
void JniInvocation::unload() noexcept {
  if (impl_) { impl_->create_vm = nullptr; impl_->get_created_vms = nullptr; impl_->module.close(); }
}

}  // namespace atl::jni
