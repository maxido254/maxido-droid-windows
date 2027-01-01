#include "atl/arm64_linux_syscalls.h"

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

  cpu.x[8] = 94; // exit_group
  cpu.x[0] = 7;
  cpu.halted = false;
  exit = dispatcher.dispatch(cpu, memory, base);
  require(exit.exit_requested && exit.exit_code == 7 && cpu.halted,
          "exit_group should return a host exit request and halt the guest");

  std::cout << "ARM64 Linux syscall subset tests passed\n";
  return 0;
}
