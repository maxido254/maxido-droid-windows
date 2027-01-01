#include "atl/arm64_linux_syscalls.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#else
#include <sys/types.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#include <random>
#endif

#include <algorithm>
#include <chrono>
#include <iostream>
#include <limits>
#include <ostream>
#include <utility>

namespace atl::arm64 {
namespace {
constexpr std::uint64_t kMaxTransferBytes = 1024ULL * 1024ULL;
constexpr std::int64_t kEinval = 22;
constexpr std::int64_t kEbadf = 9;
constexpr std::int64_t kEfault = 14;
constexpr std::int64_t kEio = 5;
constexpr std::int64_t kEnosys = 38;

bool guest_range(std::span<std::uint8_t> memory, std::uint64_t base,
                 std::uint64_t address, std::uint64_t length,
                 std::size_t& offset) {
  if (address < base) return false;
  const auto delta = address - base;
  if (delta > memory.size() || length > memory.size() - static_cast<std::size_t>(delta))
    return false;
  offset = static_cast<std::size_t>(delta);
  return true;
}

void store_u64(std::span<std::uint8_t> memory, std::size_t offset, std::uint64_t value) {
  for (unsigned i = 0; i < 8; ++i)
    memory[offset + i] = static_cast<std::uint8_t>(value >> (i * 8U));
}

std::uint64_t host_pid() noexcept {
#ifdef _WIN32
  return static_cast<std::uint64_t>(GetCurrentProcessId());
#else
  return static_cast<std::uint64_t>(getpid());
#endif
}

std::uint64_t host_tid() noexcept {
#ifdef _WIN32
  return static_cast<std::uint64_t>(GetCurrentThreadId());
#elif defined(__linux__) && defined(SYS_gettid)
  return static_cast<std::uint64_t>(syscall(SYS_gettid));
#else
  return 1;
#endif
}

std::int64_t host_write(int fd, std::span<const std::uint8_t> bytes) {
  try {
    std::ostream& stream = fd == 1 ? std::cout : std::cerr;
    stream.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    stream.flush();
    if (!stream) return -kEio;
    return static_cast<std::int64_t>(bytes.size());
  } catch (...) {
    return -kEio;
  }
}

std::int64_t fill_random(std::span<std::uint8_t> destination) {
  if (destination.empty()) return 0;
#ifdef _WIN32
  const auto status = BCryptGenRandom(
      nullptr, destination.data(), static_cast<ULONG>(destination.size()),
      BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  return status >= 0 ? static_cast<std::int64_t>(destination.size()) : -kEio;
#else
  try {
    std::random_device source;
    for (auto& byte : destination) byte = static_cast<std::uint8_t>(source());
    return static_cast<std::int64_t>(destination.size());
  } catch (...) {
    return -kEio;
  }
#endif
}
}  // namespace

LinuxSyscallDispatcher::LinuxSyscallDispatcher(WriteSink write_sink)
    : write_sink_(write_sink ? std::move(write_sink) : WriteSink(host_write)) {}

LinuxSyscallResult LinuxSyscallDispatcher::dispatch(
    CpuState& cpu, std::span<std::uint8_t> guest_memory, std::uint64_t guest_base) const {
  const std::uint64_t number = cpu.x[8];
  std::int64_t result = -kEnosys;
  LinuxSyscallResult outcome{};

  switch (number) {
    case 64: { // write(fd, buffer, count)
      const auto fd = cpu.x[0];
      const auto address = cpu.x[1];
      const auto count = cpu.x[2];
      if (fd != 1 && fd != 2) {
        result = -kEbadf;
        break;
      }
      if (count == 0) {
        result = 0;
        break;
      }
      if (count > kMaxTransferBytes) {
        result = -kEinval;
        break;
      }
      std::size_t offset = 0;
      if (!guest_range(guest_memory, guest_base, address, count, offset)) {
        result = -kEfault;
        break;
      }
      result = write_sink_(static_cast<int>(fd), guest_memory.subspan(offset, static_cast<std::size_t>(count)));
      if (result > static_cast<std::int64_t>(count)) result = static_cast<std::int64_t>(count);
      break;
    }
    case 93:  // exit
    case 94:  // exit_group
      outcome.exit_requested = true;
      outcome.exit_code = static_cast<int>(cpu.x[0] & 0xffU);
      cpu.halted = true;
      result = 0;
      break;
    case 113: { // clock_gettime(clockid, timespec*)
      const auto clock_id = cpu.x[0];
      const auto address = cpu.x[1];
      std::chrono::nanoseconds elapsed{};
      if (clock_id == 0) {
        elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch());
      } else if (clock_id == 1) {
        elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch());
      } else {
        result = -kEinval;
        break;
      }
      std::size_t offset = 0;
      if (!guest_range(guest_memory, guest_base, address, 16, offset)) {
        result = -kEfault;
        break;
      }
      const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(elapsed);
      const auto nanoseconds = elapsed - seconds;
      store_u64(guest_memory, offset, static_cast<std::uint64_t>(seconds.count()));
      store_u64(guest_memory, offset + 8, static_cast<std::uint64_t>(nanoseconds.count()));
      result = 0;
      break;
    }
    case 172: // getpid
      result = static_cast<std::int64_t>(host_pid());
      break;
    case 178: // gettid
      result = static_cast<std::int64_t>(host_tid());
      break;
    case 278: { // getrandom(buffer, count, flags)
      const auto address = cpu.x[0];
      const auto count = cpu.x[1];
      const auto flags = cpu.x[2];
      if ((flags & ~std::uint64_t{3}) != 0 || count > kMaxTransferBytes) {
        result = -kEinval;
        break;
      }
      if (count == 0) {
        result = 0;
        break;
      }
      std::size_t offset = 0;
      if (!guest_range(guest_memory, guest_base, address, count, offset)) {
        result = -kEfault;
        break;
      }
      result = fill_random(guest_memory.subspan(offset, static_cast<std::size_t>(count)));
      break;
    }
    default:
      result = -kEnosys;
      break;
  }

  if (!outcome.exit_requested)
    cpu.x[0] = static_cast<std::uint64_t>(result);
  return outcome;
}

}  // namespace atl::arm64
