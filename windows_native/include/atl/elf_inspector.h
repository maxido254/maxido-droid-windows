#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <stdexcept>
#include <vector>

namespace atl::elf {

enum class Abi {
  unknown,
  arm32,
  arm64,
  x86,
  x86_64,
};

struct Segment {
  std::uint32_t type = 0;
  std::uint32_t flags = 0;
  std::uint64_t file_offset = 0;
  std::uint64_t virtual_address = 0;
  std::uint64_t file_size = 0;
  std::uint64_t memory_size = 0;
  std::uint64_t alignment = 0;
};

struct ElfInfo {
  std::uint8_t bitness = 0;
  Abi abi = Abi::unknown;
  std::uint16_t type = 0;
  std::uint16_t machine = 0;
  bool position_independent = false;
  std::string soname;
  std::vector<std::string> needed_libraries;
  std::vector<Segment> load_segments;
};

class ElfError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Inspects ELF headers, PT_LOAD mappings and DT_NEEDED/DT_SONAME metadata.
// It does NOT map ELF images, apply relocations, resolve Android linker
// namespaces, or execute ARM code on Windows.
[[nodiscard]] ElfInfo inspect_elf(const std::filesystem::path& path,
                                  std::uint64_t max_file_size = 512ULL * 1024ULL * 1024ULL);
[[nodiscard]] ElfInfo inspect_elf_bytes(const std::vector<std::uint8_t>& bytes);
[[nodiscard]] const char* abi_name(Abi abi) noexcept;

}  // namespace atl::elf
