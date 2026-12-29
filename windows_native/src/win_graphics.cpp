#include "atl/win_graphics.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace atl::win {
namespace {
using EGLDisplay = void*;
using EGLConfig = void*;
using EGLContext = void*;
using EGLSurface = void*;
using EGLint = int;
using EGLBoolean = unsigned int;
constexpr EGLint EGL_NONE = 0x3038;
constexpr EGLint EGL_RED_SIZE = 0x3024;
constexpr EGLint EGL_GREEN_SIZE = 0x3023;
constexpr EGLint EGL_BLUE_SIZE = 0x3022;
constexpr EGLint EGL_ALPHA_SIZE = 0x3021;
constexpr EGLint EGL_SURFACE_TYPE = 0x3033;
constexpr EGLint EGL_WINDOW_BIT = 0x0004;
constexpr EGLint EGL_RENDERABLE_TYPE = 0x3040;
constexpr EGLint EGL_OPENGL_ES2_BIT = 0x0004;
constexpr EGLint EGL_CONTEXT_CLIENT_VERSION = 0x3098;
constexpr unsigned int GL_COLOR_BUFFER_BIT = 0x00004000;

void check(HMODULE module, const char* name) {
  if (!module) throw std::runtime_error(std::string("could not load ") + name + " (Win32 " + std::to_string(GetLastError()) + ")");
}
void check_egl(EGLBoolean result, const char* operation) {
  if (result == 0) throw std::runtime_error(std::string(operation) + " failed in ANGLE EGL");
}
}

struct AngleEglRuntime::Impl {
  HMODULE egl_module = nullptr;
  HMODULE gles_module = nullptr;
  EGLDisplay display = nullptr;
  EGLConfig config = nullptr;
  EGLContext context = nullptr;
  EGLSurface surface = nullptr;
  HWND window = nullptr;
  using GetDisplay = EGLDisplay (__stdcall*)(void*);
  using Initialize = EGLBoolean (__stdcall*)(EGLDisplay, EGLint*, EGLint*);
  using ChooseConfig = EGLBoolean (__stdcall*)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*);
  using CreateWindowSurface = EGLSurface (__stdcall*)(EGLDisplay, EGLConfig, HWND, const EGLint*);
  using CreateContext = EGLContext (__stdcall*)(EGLDisplay, EGLConfig, EGLContext, const EGLint*);
  using MakeCurrent = EGLBoolean (__stdcall*)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
  using SwapBuffers = EGLBoolean (__stdcall*)(EGLDisplay, EGLSurface);
  using DestroySurface = EGLBoolean (__stdcall*)(EGLDisplay, EGLSurface);
  using DestroyContext = EGLBoolean (__stdcall*)(EGLDisplay, EGLContext);
  using Terminate = EGLBoolean (__stdcall*)(EGLDisplay);
  using GetProcAddress = void* (__stdcall*)(const char*);
  GetDisplay get_display = nullptr;
  Initialize initialize_egl = nullptr;
  ChooseConfig choose_config = nullptr;
  CreateWindowSurface create_window_surface = nullptr;
  CreateContext create_context = nullptr;
  MakeCurrent make_current = nullptr;
  SwapBuffers swap_buffers = nullptr;
  DestroySurface destroy_surface = nullptr;
  DestroyContext destroy_context = nullptr;
  Terminate terminate = nullptr;
  GetProcAddress get_proc_address = nullptr;
  using Viewport = void (__stdcall*)(int, int, int, int);
  using ClearColor = void (__stdcall*)(float, float, float, float);
  using Clear = void (__stdcall*)(unsigned int);
  Viewport viewport = nullptr;
  ClearColor clear_color = nullptr;
  Clear clear = nullptr;
  std::uint32_t width = 0, height = 0;

  template <typename T> T egl_symbol(const char* name) {
    auto p = reinterpret_cast<T>(GetProcAddress_(egl_module, name));
    if (!p) throw std::runtime_error(std::string("ANGLE is missing EGL function ") + name);
    return p;
  }
  static FARPROC GetProcAddress_(HMODULE m, const char* n) { return ::GetProcAddress(m, n); }
  void reset() noexcept {
    if (make_current && display) (void)make_current(display, nullptr, nullptr, nullptr);
    if (surface && destroy_surface && display) (void)destroy_surface(display, surface);
    if (context && destroy_context && display) (void)destroy_context(display, context);
    if (display && terminate) (void)terminate(display);
    surface = nullptr; context = nullptr; display = nullptr; config = nullptr;
    if (gles_module) FreeLibrary(gles_module);
    if (egl_module) FreeLibrary(egl_module);
    gles_module = nullptr; egl_module = nullptr;
    get_display = nullptr; initialize_egl = nullptr; choose_config = nullptr;
    create_window_surface = nullptr; create_context = nullptr; make_current = nullptr;
    swap_buffers = nullptr; destroy_surface = nullptr; destroy_context = nullptr;
    terminate = nullptr; get_proc_address = nullptr;
    viewport = nullptr; clear_color = nullptr; clear = nullptr;
    window = nullptr; width = height = 0;
  }
  ~Impl() { reset(); }
};

AngleEglRuntime::AngleEglRuntime() : impl_(std::make_unique<Impl>()) {}
AngleEglRuntime::~AngleEglRuntime() = default;
AngleEglRuntime::AngleEglRuntime(AngleEglRuntime&&) noexcept = default;
AngleEglRuntime& AngleEglRuntime::operator=(AngleEglRuntime&&) noexcept = default;

void AngleEglRuntime::initialize(HWND window, std::uint32_t width, std::uint32_t height,
                                 const std::wstring& egl_dll, const std::wstring& gles_dll) {
  if (!impl_ || window == nullptr || width == 0 || height == 0) throw std::invalid_argument("ANGLE requires a valid HWND and nonzero size");
  if (initialized()) throw std::logic_error("ANGLE EGL is already initialized");
  impl_->egl_module = LoadLibraryExW(egl_dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  check(impl_->egl_module, "ANGLE libEGL.dll");
  impl_->gles_module = LoadLibraryExW(gles_dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  check(impl_->gles_module, "ANGLE libGLESv2.dll");
  try {
    impl_->get_display = impl_->egl_symbol<Impl::GetDisplay>("eglGetDisplay");
    impl_->initialize_egl = impl_->egl_symbol<Impl::Initialize>("eglInitialize");
    impl_->choose_config = impl_->egl_symbol<Impl::ChooseConfig>("eglChooseConfig");
    impl_->create_window_surface = impl_->egl_symbol<Impl::CreateWindowSurface>("eglCreateWindowSurface");
    impl_->create_context = impl_->egl_symbol<Impl::CreateContext>("eglCreateContext");
    impl_->make_current = impl_->egl_symbol<Impl::MakeCurrent>("eglMakeCurrent");
    impl_->swap_buffers = impl_->egl_symbol<Impl::SwapBuffers>("eglSwapBuffers");
    impl_->destroy_surface = impl_->egl_symbol<Impl::DestroySurface>("eglDestroySurface");
    impl_->destroy_context = impl_->egl_symbol<Impl::DestroyContext>("eglDestroyContext");
    impl_->terminate = impl_->egl_symbol<Impl::Terminate>("eglTerminate");
    impl_->get_proc_address = impl_->egl_symbol<Impl::GetProcAddress>("eglGetProcAddress");
    impl_->display = impl_->get_display(nullptr);
    if (!impl_->display) throw std::runtime_error("eglGetDisplay returned EGL_NO_DISPLAY");
    EGLint major = 0, minor = 0;
    check_egl(impl_->initialize_egl(impl_->display, &major, &minor), "eglInitialize");
    const EGLint config_attributes[] = {EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
      EGL_ALPHA_SIZE, 8, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE};
    EGLint count = 0;
    check_egl(impl_->choose_config(impl_->display, config_attributes, &impl_->config, 1, &count), "eglChooseConfig");
    if (count < 1 || !impl_->config) throw std::runtime_error("ANGLE did not provide an EGL ES2 window config");
    impl_->surface = impl_->create_window_surface(impl_->display, impl_->config, window, nullptr);
    if (!impl_->surface) throw std::runtime_error("eglCreateWindowSurface failed");
    const EGLint context_attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    impl_->context = impl_->create_context(impl_->display, impl_->config, nullptr, context_attributes);
    if (!impl_->context) throw std::runtime_error("eglCreateContext failed");
    check_egl(impl_->make_current(impl_->display, impl_->surface, impl_->surface, impl_->context), "eglMakeCurrent");
    auto resolve = [&](const char* name) -> void* {
      void* p = impl_->get_proc_address(name);
      if (!p) p = reinterpret_cast<void*>(GetProcAddress(impl_->gles_module, name));
      return p;
    };
    impl_->viewport = reinterpret_cast<Impl::Viewport>(resolve("glViewport"));
    impl_->clear_color = reinterpret_cast<Impl::ClearColor>(resolve("glClearColor"));
    impl_->clear = reinterpret_cast<Impl::Clear>(resolve("glClear"));
    if (!impl_->viewport || !impl_->clear_color || !impl_->clear) throw std::runtime_error("ANGLE is missing required GLES2 core functions");
    impl_->window = window; impl_->width = width; impl_->height = height;
    impl_->viewport(0, 0, static_cast<int>(width), static_cast<int>(height));
  } catch (...) { impl_->reset(); throw; }
}
void AngleEglRuntime::resize(std::uint32_t width, std::uint32_t height) {
  if (!initialized()) throw std::logic_error("ANGLE EGL is not initialized");
  if (width == 0 || height == 0) return;
  impl_->width = width; impl_->height = height;
  impl_->viewport(0, 0, static_cast<int>(width), static_cast<int>(height));
}
void AngleEglRuntime::clear(float r, float g, float b, float a) {
  if (!initialized()) throw std::logic_error("ANGLE EGL is not initialized");
  impl_->clear_color(r, g, b, a); impl_->clear(GL_COLOR_BUFFER_BIT);
}
void AngleEglRuntime::present() {
  if (!initialized()) throw std::logic_error("ANGLE EGL is not initialized");
  check_egl(impl_->swap_buffers(impl_->display, impl_->surface), "eglSwapBuffers");
}
void* AngleEglRuntime::resolve_egl(const char* name) const noexcept {
  if (!initialized() || !name) return nullptr;
  return reinterpret_cast<void*>(GetProcAddress(impl_->egl_module, name));
}
std::uintptr_t AngleEglRuntime::native_window_handle() const noexcept {
  return impl_ ? reinterpret_cast<std::uintptr_t>(impl_->window) : 0;
}
void* AngleEglRuntime::resolve_gles(const char* name) const noexcept {
  if (!initialized() || !name) return nullptr;
  if (void* p = impl_->get_proc_address(name)) return p;
  return reinterpret_cast<void*>(GetProcAddress(impl_->gles_module, name));
}
bool AngleEglRuntime::initialized() const noexcept { return impl_ && impl_->display && impl_->context && impl_->surface; }
void AngleEglRuntime::shutdown() noexcept { if (impl_) impl_->reset(); }

VulkanRuntime::~VulkanRuntime() { unload(); }
VulkanRuntime::VulkanRuntime(VulkanRuntime&& other) noexcept
    : module_(std::exchange(other.module_, nullptr)), get_instance_proc_addr_(std::exchange(other.get_instance_proc_addr_, nullptr)) {}
VulkanRuntime& VulkanRuntime::operator=(VulkanRuntime&& other) noexcept {
  if (this != &other) { unload(); module_ = std::exchange(other.module_, nullptr); get_instance_proc_addr_ = std::exchange(other.get_instance_proc_addr_, nullptr); }
  return *this;
}
void VulkanRuntime::load(const std::wstring& dll) {
  unload();
  module_ = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  if (!module_) throw std::runtime_error("cannot load Windows Vulkan loader (Win32 " + std::to_string(GetLastError()) + ")");
  get_instance_proc_addr_ = reinterpret_cast<void*>(GetProcAddress(module_, "vkGetInstanceProcAddr"));
  if (!get_instance_proc_addr_) { unload(); throw std::runtime_error("Vulkan loader does not export vkGetInstanceProcAddr"); }
}
void* VulkanRuntime::get_instance_proc_addr() const noexcept { return get_instance_proc_addr_; }
void* VulkanRuntime::resolve(const char* name) const noexcept {
  if (!module_ || !name) return nullptr;
  return reinterpret_cast<void*>(GetProcAddress(module_, name));
}
bool VulkanRuntime::loaded() const noexcept { return module_ != nullptr && get_instance_proc_addr_ != nullptr; }
void VulkanRuntime::unload() noexcept { if (module_) FreeLibrary(module_); module_ = nullptr; get_instance_proc_addr_ = nullptr; }


GraphicsHostServices::GraphicsHostServices(HWND window, AngleEglRuntime* angle, VulkanRuntime* vulkan)
    : window_(window), angle_(angle), vulkan_(vulkan) {
  if (!window_) throw std::invalid_argument("graphics host services require a valid HWND");
  api_.struct_size = sizeof(api_);
  api_.abi_version = ATL_ART_BRIDGE_ABI_VERSION;
  api_.backend = angle_ && angle_->initialized() ? ATL_ART_GRAPHICS_ANGLE_EGL :
      vulkan_ && vulkan_->loaded() ? ATL_ART_GRAPHICS_VULKAN_LOADER : ATL_ART_GRAPHICS_D3D11_HOST;
  api_.context = this;
  api_.resolve_egl = angle_ ? &GraphicsHostServices::resolve_egl_callback : nullptr;
  api_.resolve_gles = angle_ ? &GraphicsHostServices::resolve_gles_callback : nullptr;
  api_.resolve_vulkan = vulkan_ ? &GraphicsHostServices::resolve_vulkan_callback : nullptr;
  api_.get_native_window = &GraphicsHostServices::native_window_callback;
  api_.present = angle_ ? &GraphicsHostServices::present_callback : nullptr;
}
void* ATL_ART_CALL GraphicsHostServices::resolve_egl_callback(void* context, const char* symbol) {
  if (!context || !symbol) return nullptr;
  auto& self = *static_cast<GraphicsHostServices*>(context);
  return self.angle_ ? self.angle_->resolve_egl(symbol) : nullptr;
}
void* ATL_ART_CALL GraphicsHostServices::resolve_gles_callback(void* context, const char* symbol) {
  if (!context || !symbol) return nullptr;
  auto& self = *static_cast<GraphicsHostServices*>(context);
  return self.angle_ ? self.angle_->resolve_gles(symbol) : nullptr;
}
void* ATL_ART_CALL GraphicsHostServices::resolve_vulkan_callback(void* context, const char* symbol) {
  if (!context || !symbol) return nullptr;
  auto& self = *static_cast<GraphicsHostServices*>(context);
  return self.vulkan_ ? self.vulkan_->resolve(symbol) : nullptr;
}
std::uintptr_t ATL_ART_CALL GraphicsHostServices::native_window_callback(void* context) {
  if (!context) return 0;
  return reinterpret_cast<std::uintptr_t>(static_cast<GraphicsHostServices*>(context)->window_);
}
std::int32_t ATL_ART_CALL GraphicsHostServices::present_callback(void* context) {
  if (!context) return ATL_ART_HOST_INVALID_ARGUMENT;
  auto& self = *static_cast<GraphicsHostServices*>(context);
  try {
    if (!self.angle_ || !self.angle_->initialized()) return ATL_ART_HOST_IO_ERROR;
    self.angle_->present();
    return ATL_ART_HOST_OK;
  } catch (...) { return ATL_ART_HOST_IO_ERROR; }
}

}  // namespace atl::win
