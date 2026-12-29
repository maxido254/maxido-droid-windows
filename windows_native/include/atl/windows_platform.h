#pragma once

#ifndef _WIN32
#error "ATL Windows platform adapter must only be compiled for Windows."
#endif

#include <WinSock2.h>
#include <Windows.h>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace atl::win {

// ART's internal compatibility ABI uses a signed 32-bit pid_t. Keep it
// separate from Win32 HANDLEs, DWORD thread IDs and pointer-sized values.
using ArtPid = std::int32_t;
static_assert(sizeof(ArtPid) == 4, "ART pid_t compatibility type must be 32-bit");

ArtPid current_art_pid();

void* aligned_allocate(std::size_t size, std::size_t alignment);
void aligned_release(void* address) noexcept;

// Reserve+commit a private region with VirtualAlloc. Release with
// virtual_memory_release; do not pass this allocation to free/delete.
void* virtual_memory_allocate(std::size_t size, DWORD protection = PAGE_READWRITE);
void virtual_memory_release(void* address);

struct NativeThread {
  HANDLE handle = nullptr;
  DWORD id = 0;

  NativeThread() = default;
  ~NativeThread();
  NativeThread(const NativeThread&) = delete;
  NativeThread& operator=(const NativeThread&) = delete;
  NativeThread(NativeThread&& other) noexcept;
  NativeThread& operator=(NativeThread&& other) noexcept;
};
using ThreadEntry = unsigned (__stdcall*)(void*);
NativeThread thread_start(ThreadEntry entry, void* argument);
DWORD thread_join(NativeThread& thread, DWORD timeout_ms = INFINITE);
void thread_close(NativeThread& thread) noexcept;

using TlsKey = DWORD;
TlsKey tls_create();
void tls_set(TlsKey key, void* value);
void* tls_get(TlsKey key) noexcept;
void tls_destroy(TlsKey key) noexcept;

HMODULE load_library(std::wstring_view path);
FARPROC load_symbol(HMODULE module, const char* symbol);
void unload_library(HMODULE module) noexcept;

class WinsockSession final {
 public:
  WinsockSession();
  ~WinsockSession();
  WinsockSession(const WinsockSession&) = delete;
  WinsockSession& operator=(const WinsockSession&) = delete;
  WinsockSession(WinsockSession&& other) noexcept;
  WinsockSession& operator=(WinsockSession&& other) noexcept;
 private:
  bool active_ = false;
};

}  // namespace atl::win
