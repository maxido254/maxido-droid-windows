#pragma once

#ifndef _WIN32
#error "Windows graphics runtime adapters are only available on Windows."
#endif

#include <Windows.h>
#include "atl/art_bridge_contract.h"
#include <cstdint>
#include <memory>
#include <string>

namespace atl::win {

// EGL/GLES dispatch through ANGLE's Windows DLLs. ANGLE must be deployed next
// to the executable (libEGL.dll + libGLESv2.dll). This provides an EGL ES2
// window context; Android EGL extensions, gralloc/native buffers and every
// GLES extension are not automatically emulated.
class AngleEglRuntime final {
 public:
  AngleEglRuntime();
  ~AngleEglRuntime();
  AngleEglRuntime(const AngleEglRuntime&) = delete;
  AngleEglRuntime& operator=(const AngleEglRuntime&) = delete;
  AngleEglRuntime(AngleEglRuntime&&) noexcept;
  AngleEglRuntime& operator=(AngleEglRuntime&&) noexcept;

  void initialize(HWND window, std::uint32_t width, std::uint32_t height,
                  const std::wstring& egl_dll = L"libEGL.dll",
                  const std::wstring& gles_dll = L"libGLESv2.dll");
  void resize(std::uint32_t width, std::uint32_t height);
  void clear(float red, float green, float blue, float alpha = 1.0F);
  void present();
  [[nodiscard]] void* resolve_egl(const char* function_name) const noexcept;
  [[nodiscard]] void* resolve_gles(const char* function_name) const noexcept;
  [[nodiscard]] std::uintptr_t native_window_handle() const noexcept;
  [[nodiscard]] bool initialized() const noexcept;
  void shutdown() noexcept;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Loads the system Vulkan loader and exposes vkGetInstanceProcAddr. The
// Android Vulkan loader/ICD policy and Android-specific WSI extensions remain
// separate compatibility work; this class only verifies native Windows Vulkan
// availability and provides the standard loader entry point.
class VulkanRuntime final {
 public:
  VulkanRuntime() = default;
  ~VulkanRuntime();
  VulkanRuntime(const VulkanRuntime&) = delete;
  VulkanRuntime& operator=(const VulkanRuntime&) = delete;
  VulkanRuntime(VulkanRuntime&&) noexcept;
  VulkanRuntime& operator=(VulkanRuntime&&) noexcept;
  void load(const std::wstring& dll = L"vulkan-1.dll");
  [[nodiscard]] void* get_instance_proc_addr() const noexcept;
  [[nodiscard]] void* resolve(const char* function_name) const noexcept;
  [[nodiscard]] bool loaded() const noexcept;
  void unload() noexcept;
 private:
  HMODULE module_ = nullptr;
  void* get_instance_proc_addr_ = nullptr;
};

// Packages ANGLE/Vulkan dispatch into the versioned C ABI consumed by the ART
// bridge. This object and referenced graphics runtimes must outlive ART.
class GraphicsHostServices final {
 public:
  GraphicsHostServices(HWND window, AngleEglRuntime* angle, VulkanRuntime* vulkan);
  [[nodiscard]] const AtlArtGraphicsApiV1* api() const noexcept { return &api_; }
 private:
  static void* ATL_ART_CALL resolve_egl_callback(void* context, const char* symbol);
  static void* ATL_ART_CALL resolve_gles_callback(void* context, const char* symbol);
  static void* ATL_ART_CALL resolve_vulkan_callback(void* context, const char* symbol);
  static std::uintptr_t ATL_ART_CALL native_window_callback(void* context);
  static std::int32_t ATL_ART_CALL present_callback(void* context);
  HWND window_ = nullptr;
  AngleEglRuntime* angle_ = nullptr;
  VulkanRuntime* vulkan_ = nullptr;
  AtlArtGraphicsApiV1 api_{};
};

}  // namespace atl::win
