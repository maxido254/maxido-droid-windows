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
constexpr std::int64_t kEnomem = 12;
constexpr std::uint64_t kGuestPageSize = 4096;
constexpr std::uint64_t kMaxMmapBytes = 32ULL * 1024ULL * 1024ULL;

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

LinuxSyscallDispatcher::LinuxSyscallDispatcher(WriteSink write_sink,
                                               LinuxSyscallMemoryLayout memory_layout)
    : write_sink_(write_sink ? std::move(write_sink) : WriteSink(host_write)),
      memory_layout_(memory_layout),
      current_brk_(memory_layout.heap_begin),
      next_mmap_(memory_layout.mmap_begin) {}

LinuxSyscallResult LinuxSyscallDispatcher::dispatch(
    CpuState& cpu, std::span<std::uint8_t> guest_memory, std::uint64_t guest_base) {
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
    case 214: { // brk(new_break)
      const auto requested = cpu.x[0];
      if (memory_layout_.heap_begin == 0 || memory_layout_.heap_end <= memory_layout_.heap_begin) {
        result = -kEnomem;
        break;
      }
      if (requested == 0) {
        result = static_cast<std::int64_t>(current_brk_);
        break;
      }
      if (requested < memory_layout_.heap_begin || requested > memory_layout_.heap_end) {
        // Linux brk reports the current break on allocation failure.
        result = static_cast<std::int64_t>(current_brk_);
        break;
      }
      std::size_t old_offset = 0;
      std::size_t new_offset = 0;
      const auto clear_begin = std::min(current_brk_, requested);
      const auto clear_end = std::max(current_brk_, requested);
      if (!guest_range(guest_memory, guest_base, clear_begin, clear_end - clear_begin, old_offset) ||
          !guest_range(guest_memory, guest_base, clear_end, 0, new_offset)) {
        result = static_cast<std::int64_t>(current_brk_);
        break;
      }
      if (requested > current_brk_)
        std::fill(guest_memory.begin() + static_cast<std::ptrdiff_t>(old_offset),
                  guest_memory.begin() + static_cast<std::ptrdiff_t>(old_offset + (requested - current_brk_)), 0);
      else if (requested < current_brk_)
        std::fill(guest_memory.begin() + static_cast<std::ptrdiff_t>(old_offset),
                  guest_memory.begin() + static_cast<std::ptrdiff_t>(old_offset + (current_brk_ - requested)), 0);
      current_brk_ = requested;
      result = static_cast<std::int64_t>(current_brk_);
      break;
    }
    case 215: { // munmap(address, length) — exact whole diagnostic mappings only.
      const auto address = cpu.x[0];
      const auto length = cpu.x[1];
      if (length == 0 || (address % kGuestPageSize) != 0) {
        result = -kEinval;
        break;
      }
      std::size_t offset = 0;
      if (!guest_range(guest_memory, guest_base, address, length, offset)) {
        result = -kEfault;
        break;
      }
      const auto mapping = std::find_if(mappings_.begin(), mappings_.end(),
          [address, length](const Mapping& item) {
            return item.active && item.address == address && item.size == length;
          });
      if (mapping == mappings_.end()) {
        result = -kEinval;
        break;
      }
      std::fill(guest_memory.begin() + static_cast<std::ptrdiff_t>(offset),
                guest_memory.begin() + static_cast<std::ptrdiff_t>(offset + static_cast<std::size_t>(length)), 0);
      mapping->active = false;
      result = 0;
      break;
    }
    case 222: { // mmap(addr, length, prot, flags, fd, offset) — anonymous/private only.
      const auto requested_address = cpu.x[0]; // Advisory hint; never honored as MAP_FIXED.
      const auto length = cpu.x[1];
      const auto protection = cpu.x[2];
      const auto flags = cpu.x[3];
      const auto fd = cpu.x[4];
      const auto file_offset = cpu.x[5];
      (void)requested_address;
      if (length == 0 || length > kMaxMmapBytes ||
          protection > 7 || flags != 0x22 || fd != std::numeric_limits<std::uint64_t>::max() ||
          file_offset != 0) {
        result = -kEinval;
        break;
      }
      if (memory_layout_.mmap_begin == 0 || memory_layout_.mmap_end <= memory_layout_.mmap_begin) {
        result = -kEnomem;
        break;
      }
      if (length > std::numeric_limits<std::uint64_t>::max() - (kGuestPageSize - 1)) {
        result = -kEinval;
        break;
      }
      const auto rounded = (length + kGuestPageSize - 1) & ~(kGuestPageSize - 1);
      if (next_mmap_ > memory_layout_.mmap_end || rounded > memory_layout_.mmap_end - next_mmap_) {
        result = -kEnomem;
        break;
      }
      std::size_t offset = 0;
      if (!guest_range(guest_memory, guest_base, next_mmap_, rounded, offset)) {
        result = -kEfault;
        break;
      }
      std::fill(guest_memory.begin() + static_cast<std::ptrdiff_t>(offset),
                guest_memory.begin() + static_cast<std::ptrdiff_t>(offset + static_cast<std::size_t>(rounded)), 0);
      mappings_.push_back(Mapping{next_mmap_, rounded, true});
      result = static_cast<std::int64_t>(next_mmap_);
      next_mmap_ += rounded;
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
