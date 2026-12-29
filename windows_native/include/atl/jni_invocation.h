#pragma once

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(_WIN32)
#define ATL_JNI_CALL __stdcall
#else
#define ATL_JNI_CALL
#endif

namespace atl::jni {

using JInt = std::int32_t;
using JSize = std::int32_t;
using JBoolean = std::uint8_t;
using JavaVM = void;
using JNIEnv = void;

inline constexpr JInt JNI_VERSION_1_6 = 0x00010006;
inline constexpr JInt JNI_VERSION_1_8 = 0x00010008;
inline constexpr JInt JNI_OK = 0;

struct JavaVMOption {
  char* option_string = nullptr;
  void* extra_info = nullptr;
};

struct JavaVMInitArgs {
  JInt version = JNI_VERSION_1_8;
  JInt option_count = 0;
  JavaVMOption* options = nullptr;
  JBoolean ignore_unrecognized = 0;
};

class JniError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Loads the standard JNI Invocation API exports from an ART runtime module.
// JNIEnv/JavaVM remain opaque: only the runtime implementation may provide
// their function tables. This avoids fabricating a partial, ABI-incompatible
// JNIEnv table in the host.
class JniInvocation final {
 public:
  JniInvocation() = default;
  ~JniInvocation();
  JniInvocation(const JniInvocation&) = delete;
  JniInvocation& operator=(const JniInvocation&) = delete;
  JniInvocation(JniInvocation&&) noexcept;
  JniInvocation& operator=(JniInvocation&&) noexcept;

  void load(const std::filesystem::path& art_module);
  [[nodiscard]] bool loaded() const noexcept;
  [[nodiscard]] JInt create_vm(JavaVM** vm, JNIEnv** env, JavaVMInitArgs& args);
  [[nodiscard]] JInt get_created_vms(JavaVM** vms, JSize capacity, JSize* count);
  [[nodiscard]] void* symbol(const char* name) const noexcept;
  void unload() noexcept;

 private:
  struct Impl;
  Impl* impl_ = nullptr;
};

}  // namespace atl::jni
