#include "atl/arm64_linux_syscalls.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
  }
}

std::int64_t signed_x0(const atl::arm64::CpuState& cpu) {
  return static_cast<std::int64_t>(cpu.x[0]);
}
void put_string(std::vector<std::uint8_t>& memory, std::size_t offset, const std::string& value) {
  for (std::size_t i = 0; i < value.size(); ++i)
    memory[offset + i] = static_cast<std::uint8_t>(value[i]);
}
std::uint64_t read_u64(const std::vector<std::uint8_t>& memory, std::size_t offset) {
  std::uint64_t value = 0;
  for (unsigned i = 0; i < 8; ++i)
    value |= static_cast<std::uint64_t>(memory[offset + i]) << (i * 8U);
  return value;
}
}  // namespace

int main() {
  constexpr std::uint64_t base = 0x50000000ULL;
  std::vector<std::uint8_t> memory(512, 0);
  std::string output;
  atl::arm64::LinuxSyscallDispatcher dispatcher(
      [&output](int fd, std::span<const std::uint8_t> bytes) -> std::int64_t {
        if (fd != 1 && fd != 2) return -9;
        output.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return static_cast<std::int64_t>(bytes.size());
      });

  atl::arm64::CpuState cpu{};
  cpu.x[8] = 64; // write
  cpu.x[0] = 1;
  cpu.x[1] = base + 16;
  cpu.x[2] = 5;
  put_string(memory, 16, "hello");
  auto exit = dispatcher.dispatch(cpu, memory, base);
  require(!exit.exit_requested && signed_x0(cpu) == 5 && output == "hello",
          "write should copy only a checked guest range to the configured sink");

  cpu.x[8] = 64;
  cpu.x[0] = 3;
  cpu.x[1] = base + 16;
  cpu.x[2] = 5;
  (void)dispatcher.dispatch(cpu, memory, base);
  require(signed_x0(cpu) == -9, "write to an unsupported descriptor should return EBADF");

  cpu.x[8] = 64;
  cpu.x[0] = 1;
  cpu.x[1] = base + memory.size() - 2;
  cpu.x[2] = 8;
  (void)dispatcher.dispatch(cpu, memory, base);
  require(signed_x0(cpu) == -14, "out-of-range write buffer should return EFAULT");

  cpu.x[8] = 172; // getpid
  (void)dispatcher.dispatch(cpu, memory, base);
  require(cpu.x[0] > 0, "getpid should return the host process id");

  cpu.x[8] = 178; // gettid
  (void)dispatcher.dispatch(cpu, memory, base);
  require(cpu.x[0] > 0, "gettid should return a nonzero host thread id");

  cpu.x[8] = 113; // clock_gettime(CLOCK_REALTIME)
  cpu.x[0] = 0;
  cpu.x[1] = base + 64;
  (void)dispatcher.dispatch(cpu, memory, base);
  const auto nanoseconds = read_u64(memory, 72);
  require(signed_x0(cpu) == 0 && nanoseconds < 1000000000ULL,
          "clock_gettime should write a valid 64-bit timespec");

  cpu.x[8] = 113;
  cpu.x[0] = 99;
  cpu.x[1] = base + 64;
  (void)dispatcher.dispatch(cpu, memory, base);
  require(signed_x0(cpu) == -22, "unknown clock ids should return EINVAL");

  cpu.x[8] = 278; // getrandom
  cpu.x[0] = base + 128;
  cpu.x[1] = 32;
  cpu.x[2] = 0;
  (void)dispatcher.dispatch(cpu, memory, base);
  require(signed_x0(cpu) == 32, "getrandom should fill a bounded guest buffer");

  cpu.x[8] = 9999;
  (void)dispatcher.dispatch(cpu, memory, base);
  require(signed_x0(cpu) == -38, "unknown syscall should fail with ENOSYS");

  // A separate bounded arena backs diagnostic brk and anonymous mmap calls.
  constexpr std::uint64_t heap_begin = base + 4096;
  constexpr std::uint64_t heap_end = base + 8192;
  constexpr std::uint64_t mmap_begin = base + 8192;
  constexpr std::uint64_t mmap_end = base + 16384;
  std::vector<std::uint8_t> arena(16384, 0);
  const atl::arm64::LinuxSyscallMemoryLayout layout{
    heap_begin, heap_end, mmap_begin, mmap_end
  };
  atl::arm64::LinuxSyscallDispatcher memory_dispatcher({}, layout);
  atl::arm64::CpuState memory_cpu{};

  memory_cpu.x[8] = 214; // brk(0) queries the initial program break.
  (void)memory_dispatcher.dispatch(memory_cpu, arena, base);
  require(memory_cpu.x[0] == heap_begin, "brk(0) should return the initial heap break");

  memory_cpu.x[8] = 214;
  memory_cpu.x[0] = heap_begin + 64;
  (void)memory_dispatcher.dispatch(memory_cpu, arena, base);
  require(memory_cpu.x[0] == heap_begin + 64, "brk should grow inside its reserved arena");
  arena[4096 + 48] = 0xA5;
  memory_cpu.x[8] = 214;
  memory_cpu.x[0] = heap_begin + 32;
  (void)memory_dispatcher.dispatch(memory_cpu, arena, base);
  require(memory_cpu.x[0] == heap_begin + 32 && arena[4096 + 48] == 0,
          "shrinking brk should clear the released guest heap bytes");

  memory_cpu.x[8] = 214;
  memory_cpu.x[0] = heap_end + 1;
  (void)memory_dispatcher.dispatch(memory_cpu, arena, base);
  require(memory_cpu.x[0] == heap_begin + 32,
          "out-of-range brk should preserve and return the current break");

  memory_cpu.x[8] = 222; // mmap(NULL, 5000, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0)
  memory_cpu.x[0] = 0;
  memory_cpu.x[1] = 5000;
  memory_cpu.x[2] = 3;
  memory_cpu.x[3] = 0x22;
  memory_cpu.x[4] = ~std::uint64_t{0};
  memory_cpu.x[5] = 0;
  (void)memory_dispatcher.dispatch(memory_cpu, arena, base);
  const auto mapped_address = memory_cpu.x[0];
  require(mapped_address == mmap_begin,
          "anonymous mmap should allocate from the bounded mapping arena");
  require(std::all_of(arena.begin() + 8192, arena.begin() + 8192 + 8192,
                      [](std::uint8_t value) { return value == 0; }),
          "anonymous mmap memory should be zero-filled");

  arena[8192 + 7] = 0x5A;
  memory_cpu.x[8] = 215; // munmap(address, rounded length)
  memory_cpu.x[0] = mapped_address;
  memory_cpu.x[1] = 8192;
  (void)memory_dispatcher.dispatch(memory_cpu, arena, base);
  require(signed_x0(memory_cpu) == 0 && arena[8192 + 7] == 0,
          "munmap should clear and release an exact diagnostic mapping");

  memory_cpu.x[8] = 215;
  memory_cpu.x[0] = mapped_address;
  memory_cpu.x[1] = 8192;
  (void)memory_dispatcher.dispatch(memory_cpu, arena, base);
  require(signed_x0(memory_cpu) == -22,
          "munmap should reject unknown or already released mappings");

  memory_cpu.x[8] = 222;
  memory_cpu.x[0] = 0;
  memory_cpu.x[1] = 4096;
  memory_cpu.x[2] = 3;
  memory_cpu.x[3] = 0x02; // MAP_PRIVATE without MAP_ANONYMOUS is unsupported.
  memory_cpu.x[4] = ~std::uint64_t{0};
  memory_cpu.x[5] = 0;
  (void)memory_dispatcher.dispatch(memory_cpu, arena, base);
  require(signed_x0(memory_cpu) == -22,
          "mmap should reject file-backed or unsupported mapping flags");

  memory_cpu.x[8] = 222;
  memory_cpu.x[0] = 0;
  memory_cpu.x[1] = 4096;
  memory_cpu.x[2] = 3;
  memory_cpu.x[3] = 0x22;
  memory_cpu.x[4] = ~std::uint64_t{0};
  memory_cpu.x[5] = 0;
  (void)memory_dispatcher.dispatch(memory_cpu, arena, base);
  require(signed_x0(memory_cpu) == -12,
          "mmap should return ENOMEM when the bounded mapping arena is exhausted");

  cpu.x[8] = 94; // exit_group
  cpu.x[0] = 7;
  cpu.halted = false;
  exit = dispatcher.dispatch(cpu, memory, base);
  require(exit.exit_requested && exit.exit_code == 7 && cpu.halted,
          "exit_group should return a host exit request and halt the guest");

  std::cout << "ARM64 Linux syscall subset tests passed\n";
  return 0;
}
