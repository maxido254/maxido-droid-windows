#include "atl/windows_platform.h"

#include <WinSock2.h>
#include <WS2tcpip.h>
#include <malloc.h>
#include <process.h>

#include <cerrno>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>

namespace atl::win {
namespace {

[[noreturn]] void throw_win32(const char* operation, DWORD error = GetLastError()) {
  throw std::runtime_error(std::string(operation) + " failed (Win32 error " +
                           std::to_string(error) + ")");
}

}  // namespace

ArtPid current_art_pid() {
  const DWORD pid = GetCurrentProcessId();
  if (pid == 0 || pid > static_cast<DWORD>(std::numeric_limits<ArtPid>::max())) {
    throw std::runtime_error("Windows process ID cannot be represented by ART's signed 32-bit pid_t");
  }
  return static_cast<ArtPid>(pid);
}

void* aligned_allocate(std::size_t size, std::size_t alignment) {
  if (size == 0 || alignment < sizeof(void*) || (alignment & (alignment - 1)) != 0) {
    throw std::invalid_argument("aligned allocation requires nonzero size and power-of-two alignment >= pointer size");
  }
  void* result = _aligned_malloc(size, alignment);
  if (result == nullptr) throw std::bad_alloc();
  return result;
}

void aligned_release(void* address) noexcept { _aligned_free(address); }

void* virtual_memory_allocate(std::size_t size, DWORD protection) {
  if (size == 0) throw std::invalid_argument("virtual memory allocation size must be nonzero");
  void* address = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, protection);
  if (address == nullptr) throw_win32("VirtualAlloc");
  return address;
}

void virtual_memory_release(void* address) {
  if (address != nullptr && !VirtualFree(address, 0, MEM_RELEASE)) throw_win32("VirtualFree");
}

NativeThread::~NativeThread() { thread_close(*this); }

NativeThread::NativeThread(NativeThread&& other) noexcept
    : handle(std::exchange(other.handle, nullptr)), id(std::exchange(other.id, 0)) {}

NativeThread& NativeThread::operator=(NativeThread&& other) noexcept {
  if (this != &other) {
    thread_close(*this);
    handle = std::exchange(other.handle, nullptr);
    id = std::exchange(other.id, 0);
  }
  return *this;
}

NativeThread thread_start(ThreadEntry entry, void* argument) {
  if (entry == nullptr) throw std::invalid_argument("thread entry must not be null");
  NativeThread result;
  unsigned thread_id = 0;
  const std::uintptr_t raw_handle = _beginthreadex(nullptr, 0, entry, argument, 0, &thread_id);
  if (raw_handle == 0) {
    throw std::runtime_error("_beginthreadex failed (CRT error " + std::to_string(errno) + ")");
  }
  result.handle = reinterpret_cast<HANDLE>(raw_handle);
  result.id = static_cast<DWORD>(thread_id);
  return result;
}

DWORD thread_join(NativeThread& thread, DWORD timeout_ms) {
  if (thread.handle == nullptr) throw std::invalid_argument("cannot join an empty thread handle");
  const DWORD wait = WaitForSingleObject(thread.handle, timeout_ms);
  if (wait == WAIT_FAILED) throw_win32("WaitForSingleObject");
  if (wait == WAIT_TIMEOUT) throw std::runtime_error("thread join timed out");
  if (wait != WAIT_OBJECT_0) throw std::runtime_error("thread join returned an unexpected wait status");
  DWORD exit_code = 0;
  if (!GetExitCodeThread(thread.handle, &exit_code)) throw_win32("GetExitCodeThread");
  return exit_code;
}

void thread_close(NativeThread& thread) noexcept {
  if (thread.handle != nullptr) CloseHandle(thread.handle);
  thread.handle = nullptr;
  thread.id = 0;
}

TlsKey tls_create() {
  const DWORD key = TlsAlloc();
  if (key == TLS_OUT_OF_INDEXES) throw_win32("TlsAlloc");
  return key;
}

void tls_set(TlsKey key, void* value) {
  if (!TlsSetValue(key, value)) throw_win32("TlsSetValue");
}

void* tls_get(TlsKey key) noexcept { return TlsGetValue(key); }
void tls_destroy(TlsKey key) noexcept { TlsFree(key); }

HMODULE load_library(std::wstring_view path) {
  if (path.empty()) throw std::invalid_argument("library path must not be empty");
  const std::wstring terminated(path);
  HMODULE module = LoadLibraryExW(terminated.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS |
                                                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
  if (module == nullptr) throw_win32("LoadLibraryExW");
  return module;
}

FARPROC load_symbol(HMODULE module, const char* symbol) {
  if (module == nullptr || symbol == nullptr) throw std::invalid_argument("module and symbol are required");
  FARPROC result = GetProcAddress(module, symbol);
  if (result == nullptr) throw_win32("GetProcAddress");
  return result;
}

void unload_library(HMODULE module) noexcept {
  if (module != nullptr) FreeLibrary(module);
}

WinsockSession::WinsockSession() {
  WSADATA data{};
  const int result = WSAStartup(MAKEWORD(2, 2), &data);
  if (result != 0) throw_win32("WSAStartup", static_cast<DWORD>(result));
  active_ = true;
}

WinsockSession::~WinsockSession() {
  if (active_) WSACleanup();
}

WinsockSession::WinsockSession(WinsockSession&& other) noexcept : active_(std::exchange(other.active_, false)) {}

WinsockSession& WinsockSession::operator=(WinsockSession&& other) noexcept {
  if (this != &other) {
    if (active_) WSACleanup();
    active_ = std::exchange(other.active_, false);
  }
  return *this;
}

}  // namespace atl::win
