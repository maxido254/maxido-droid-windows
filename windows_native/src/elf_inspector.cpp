#include "atl/elf_inspector.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace atl::elf {
namespace {
constexpr std::uint8_t kElfMagic[] = {0x7F, 'E', 'L', 'F'};
constexpr std::uint8_t kElfClass32 = 1;
constexpr std::uint8_t kElfClass64 = 2;
constexpr std::uint8_t kElfLittleEndian = 1;
constexpr std::uint16_t kEtDyn = 3;
constexpr std::uint32_t kPtLoad = 1;
constexpr std::uint32_t kPtDynamic = 2;
constexpr std::uint64_t kDtNull = 0;
constexpr std::uint64_t kDtNeeded = 1;
constexpr std::uint64_t kDtStrtab = 5;
constexpr std::uint64_t kDtStrsz = 10;
constexpr std::uint64_t kDtSoname = 14;

void require_range(std::size_t size, std::uint64_t offset, std::uint64_t length,
                   const char* what) {
  if (offset > size || length > static_cast<std::uint64_t>(size) - offset) {
    throw ElfError(std::string("ELF ") + what + " is outside the file");
  }
}

std::uint16_t u16(const std::vector<std::uint8_t>& b, std::size_t p) {
  require_range(b.size(), p, 2, "16-bit field");
  return static_cast<std::uint16_t>(b[p]) |
         static_cast<std::uint16_t>(static_cast<std::uint16_t>(b[p + 1]) << 8);
}

std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t p) {
  require_range(b.size(), p, 4, "32-bit field");
  return static_cast<std::uint32_t>(b[p]) |
         (static_cast<std::uint32_t>(b[p + 1]) << 8) |
         (static_cast<std::uint32_t>(b[p + 2]) << 16) |
         (static_cast<std::uint32_t>(b[p + 3]) << 24);
}

std::uint64_t u64(const std::vector<std::uint8_t>& b, std::size_t p) {
  require_range(b.size(), p, 8, "64-bit field");
  return static_cast<std::uint64_t>(u32(b, p)) |
         (static_cast<std::uint64_t>(u32(b, p + 4)) << 32);
}

std::string string_at(const std::vector<std::uint8_t>& bytes,
                      std::uint64_t string_table_offset,
                      std::uint64_t string_table_size,
                      std::uint64_t string_offset) {
  if (string_offset >= string_table_size) throw ElfError("ELF dynamic string offset is out of range");
  const std::uint64_t start = string_table_offset + string_offset;
  require_range(bytes.size(), start, string_table_size - string_offset, "dynamic string");
  const auto begin = bytes.begin() + static_cast<std::ptrdiff_t>(start);
  const auto end = bytes.begin() + static_cast<std::ptrdiff_t>(start + string_table_size - string_offset);
  const auto nul = std::find(begin, end, 0);
  if (nul == end) throw ElfError("ELF dynamic string is not NUL terminated");
  return std::string(begin, nul);
}

std::uint64_t virtual_to_file(const std::vector<Segment>& loads, std::uint64_t address,
                              std::uint64_t length) {
  for (const auto& segment : loads) {
    if (address < segment.virtual_address) continue;
    const std::uint64_t delta = address - segment.virtual_address;
    if (delta > segment.file_size || length > segment.file_size - delta) continue;
    if (segment.file_offset > std::numeric_limits<std::uint64_t>::max() - delta) break;
    return segment.file_offset + delta;
  }
  throw ElfError("ELF virtual address does not map to file-backed PT_LOAD data");
}

Abi machine_abi(std::uint16_t machine, std::uint8_t bitness) {
  switch (machine) {
    case 40: return bitness == 32 ? Abi::arm32 : Abi::unknown;  // EM_ARM
    case 183: return bitness == 64 ? Abi::arm64 : Abi::unknown; // EM_AARCH64
    case 3: return bitness == 32 ? Abi::x86 : Abi::unknown;    // EM_386
    case 62: return bitness == 64 ? Abi::x86_64 : Abi::unknown; // EM_X86_64
    default: return Abi::unknown;
  }
}

}  // namespace

const char* abi_name(Abi abi) noexcept {
  switch (abi) {
    case Abi::arm32: return "armeabi-v7a";
    case Abi::arm64: return "arm64-v8a";
    case Abi::x86: return "x86";
    case Abi::x86_64: return "x86_64";
    default: return "unknown";
  }
}

ElfInfo inspect_elf_bytes(const std::vector<std::uint8_t>& bytes) {
  if (bytes.size() < 16) throw ElfError("ELF identification is truncated");
  for (std::size_t i = 0; i < std::size(kElfMagic); ++i) {
    if (bytes[i] != kElfMagic[i]) throw ElfError("invalid ELF magic");
  }
  const std::uint8_t elf_class = bytes[4];
  const std::uint8_t data = bytes[5];
  if (elf_class != kElfClass32 && elf_class != kElfClass64) throw ElfError("unsupported ELF class");
  if (data != kElfLittleEndian) throw ElfError("only little-endian Android ELF is supported");
  if (bytes[6] != 1) throw ElfError("unsupported ELF identification version");

  const bool is64 = elf_class == kElfClass64;
  const std::uint8_t bitness = is64 ? 64 : 32;
  const std::size_t header_size = is64 ? 64 : 52;
  require_range(bytes.size(), 0, header_size, "header");
  const std::uint16_t type = u16(bytes, 16);
  const std::uint16_t machine = u16(bytes, 18);
  if (u32(bytes, 20) != 1) throw ElfError("unsupported ELF header version");
  if (type != kEtDyn) throw ElfError("Android native libraries must be ET_DYN shared objects");
  const std::uint16_t ehsize = u16(bytes, is64 ? 52 : 40);
  if (ehsize != header_size) throw ElfError("ELF header size does not match its class");

  const std::uint64_t phoff = is64 ? u64(bytes, 32) : u32(bytes, 28);
  const std::uint16_t phentsize = u16(bytes, is64 ? 54 : 42);
  const std::uint16_t phnum = u16(bytes, is64 ? 56 : 44);
  const std::uint16_t expected_phentsize = is64 ? 56 : 32;
  if (phnum == 0 || phnum > 4096) throw ElfError("ELF program header count is invalid");
  if (phentsize != expected_phentsize) throw ElfError("ELF program header entry size is invalid");
  const std::uint64_t phbytes = static_cast<std::uint64_t>(phentsize) * phnum;
  require_range(bytes.size(), phoff, phbytes, "program header table");

  ElfInfo info;
  info.bitness = bitness;
  info.abi = machine_abi(machine, bitness);
  info.type = type;
  info.machine = machine;
  info.position_independent = true;

  std::vector<Segment> all_segments;
  std::vector<Segment> dynamic_segments;
  for (std::uint16_t i = 0; i < phnum; ++i) {
    const std::size_t p = static_cast<std::size_t>(phoff + static_cast<std::uint64_t>(i) * phentsize);
    Segment s;
    s.type = u32(bytes, p);
    if (is64) {
      s.flags = u32(bytes, p + 4);
      s.file_offset = u64(bytes, p + 8);
      s.virtual_address = u64(bytes, p + 16);
      s.file_size = u64(bytes, p + 32);
      s.memory_size = u64(bytes, p + 40);
      s.alignment = u64(bytes, p + 48);
    } else {
      s.file_offset = u32(bytes, p + 4);
      s.virtual_address = u32(bytes, p + 8);
      s.file_size = u32(bytes, p + 16);
      s.memory_size = u32(bytes, p + 20);
      s.flags = u32(bytes, p + 24);
      s.alignment = u32(bytes, p + 28);
    }
    if (s.file_size > s.memory_size) throw ElfError("ELF segment file size exceeds memory size");
    require_range(bytes.size(), s.file_offset, s.file_size, "segment data");
    all_segments.push_back(s);
    if (s.type == kPtLoad) {
      info.load_segments.push_back(s);
    } else if (s.type == kPtDynamic) {
      dynamic_segments.push_back(s);
    }
  }
  if (info.load_segments.empty()) throw ElfError("ELF shared object has no PT_LOAD segments");

  for (const auto& dynamic : dynamic_segments) {
    const std::size_t entry_size = is64 ? 16 : 8;
    if (dynamic.file_size % entry_size != 0) throw ElfError("ELF PT_DYNAMIC size is not entry aligned");
    std::uint64_t strtab_address = 0;
    std::uint64_t strtab_size = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> string_refs;
    bool terminated = false;
    for (std::uint64_t offset = 0; offset < dynamic.file_size; offset += entry_size) {
      const std::size_t p = static_cast<std::size_t>(dynamic.file_offset + offset);
      const std::uint64_t tag = is64 ? u64(bytes, p) : u32(bytes, p);
      const std::uint64_t value = is64 ? u64(bytes, p + 8) : u32(bytes, p + 4);
      if (tag == kDtNull) { terminated = true; break; }
      if (tag == kDtStrtab) strtab_address = value;
      else if (tag == kDtStrsz) strtab_size = value;
      else if (tag == kDtNeeded || tag == kDtSoname) string_refs.emplace_back(tag, value);
    }
    if (!terminated) throw ElfError("ELF PT_DYNAMIC table is missing DT_NULL");
    if (string_refs.empty()) continue;
    if (strtab_address == 0 || strtab_size == 0) throw ElfError("ELF dynamic strings are referenced without DT_STRTAB/DT_STRSZ");
    const std::uint64_t strtab_offset = virtual_to_file(info.load_segments, strtab_address, strtab_size);
    for (const auto& [tag, value] : string_refs) {
      auto name = string_at(bytes, strtab_offset, strtab_size, value);
      if (name.empty()) throw ElfError("ELF dynamic library name is empty");
      if (tag == kDtSoname) info.soname = std::move(name);
      else info.needed_libraries.push_back(std::move(name));
    }
  }
  return info;
}

ElfInfo inspect_elf(const std::filesystem::path& path, std::uint64_t max_file_size) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(path, ec);
  if (ec) throw ElfError("could not read ELF file size: " + ec.message());
  if (size > max_file_size) throw ElfError("ELF file exceeds configured size limit");
  if (size > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
    throw ElfError("ELF file is too large for this host process");
  }
  std::ifstream input(path, std::ios::binary);
  if (!input) throw ElfError("could not open ELF file");
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  if (!bytes.empty()) input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!input && !bytes.empty()) throw ElfError("could not read complete ELF file");
  return inspect_elf_bytes(bytes);
}

}  // namespace atl::elf
