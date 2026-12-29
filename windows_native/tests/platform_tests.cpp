#include "atl/windows_platform.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

unsigned __stdcall increment_thread(void* context) {
  auto* value = static_cast<std::atomic<unsigned>*>(context);
  value->fetch_add(1, std::memory_order_relaxed);
  return 42;
}

void require(bool condition, const char* message) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
  }
}

}  // namespace

int main() {
  const atl::win::ArtPid pid = atl::win::current_art_pid();
  require(pid > 0, "32-bit ART process identifier is positive");

  void* aligned = atl::win::aligned_allocate(4096, 64);
  require((reinterpret_cast<std::uintptr_t>(aligned) & 63U) == 0, "aligned allocation alignment");
  std::memset(aligned, 0x5A, 4096);
  atl::win::aligned_release(aligned);

  auto* memory = static_cast<unsigned char*>(atl::win::virtual_memory_allocate(4096));
  memory[0] = 0xA5;
  require(memory[0] == 0xA5, "VirtualAlloc memory is writable");
  atl::win::virtual_memory_release(memory);

  const auto tls = atl::win::tls_create();
  int marker = 17;
  atl::win::tls_set(tls, &marker);
  require(atl::win::tls_get(tls) == &marker, "TLS round trip");
  atl::win::tls_destroy(tls);

  std::atomic<unsigned> count{0};
  auto thread = atl::win::thread_start(increment_thread, &count);
  const DWORD exit_code = atl::win::thread_join(thread);
  atl::win::thread_close(thread);
  require(exit_code == 42 && count.load() == 1, "native thread create/join");

  HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
  require(kernel != nullptr, "kernel32 is loaded");
  require(atl::win::load_symbol(kernel, "GetCurrentProcessId") != nullptr, "GetProcAddress");

  atl::win::WinsockSession winsock;
  std::puts("PASS: Win32 PID, aligned memory, virtual memory, thread, TLS, DLL lookup, Winsock");
  return 0;
}
