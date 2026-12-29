#include "atl/elf_loader.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <map>
#include <set>

namespace atl::elf {
namespace {
constexpr std::uint32_t PT_LOAD = 1;
constexpr std::uint32_t PT_DYNAMIC = 2;
constexpr std::int64_t DT_NULL = 0;
constexpr std::int64_t DT_NEEDED = 1;
constexpr std::int64_t DT_PLTRELSZ = 2;
constexpr std::int64_t DT_STRTAB = 5;
constexpr std::int64_t DT_SYMTAB = 6;
constexpr std::int64_t DT_RELA = 7;
constexpr std::int64_t DT_RELASZ = 8;
constexpr std::int64_t DT_RELAENT = 9;
constexpr std::int64_t DT_STRSZ = 10;
constexpr std::int64_t DT_SYMENT = 11;
constexpr std::int64_t DT_SONAME = 14;
constexpr std::int64_t DT_JMPREL = 23;
constexpr std::int64_t DT_PLTREL = 20;
constexpr std::int64_t DT_REL = 17;
constexpr std::int64_t DT_RELSZ = 18;
constexpr std::int64_t DT_TEXTREL = 22;
constexpr std::uint16_t ET_DYN = 3;
constexpr std::uint16_t EM_X86_64 = 62;
constexpr std::uint16_t EM_AARCH64 = 183;

std::uint16_t u16(const std::vector<std::uint8_t>& b, std::size_t o) {
  if (o > b.size() || b.size() - o < 2) throw LoaderError("ELF read outside file (u16)");
  return static_cast<std::uint16_t>(b[o]) | (static_cast<std::uint16_t>(b[o + 1]) << 8);
}
std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t o) {
  if (o > b.size() || b.size() - o < 4) throw LoaderError("ELF read outside file (u32)");
  return static_cast<std::uint32_t>(b[o]) | (static_cast<std::uint32_t>(b[o + 1]) << 8) |
      (static_cast<std::uint32_t>(b[o + 2]) << 16) | (static_cast<std::uint32_t>(b[o + 3]) << 24);
}
std::uint64_t u64(const std::vector<std::uint8_t>& b, std::size_t o) {
  return static_cast<std::uint64_t>(u32(b, o)) | (static_cast<std::uint64_t>(u32(b, o + 4)) << 32);
}
std::uint64_t align_down(std::uint64_t value, std::uint64_t alignment) {
  return value & ~(alignment - 1);
}
std::uint64_t align_up(std::uint64_t value, std::uint64_t alignment) {
  if (value > std::numeric_limits<std::uint64_t>::max() - (alignment - 1)) throw LoaderError("ELF address overflow");
  return (value + alignment - 1) & ~(alignment - 1);
}
void bounds(const std::vector<std::uint8_t>& bytes, std::uint64_t offset, std::uint64_t size, const char* what) {
  if (offset > bytes.size() || size > bytes.size() - static_cast<std::size_t>(offset)) throw LoaderError(std::string(what) + " exceeds ELF file bounds");
}
struct ProgramHeader {
  std::uint32_t type;
  std::uint32_t flags;
  std::uint64_t offset;
  std::uint64_t vaddr;
  std::uint64_t filesz;
  std::uint64_t memsz;
  std::uint64_t align;
};
struct DynamicEntry { std::int64_t tag; std::uint64_t value; };
struct Rela { std::uint64_t offset; std::uint64_t info; std::int64_t addend; };
struct Symbol { std::uint32_t name; std::uint8_t info; std::uint8_t other; std::uint16_t shndx; std::uint64_t value; std::uint64_t size; };

std::uint64_t add_signed(std::uint64_t base, std::int64_t addend) {
  if (addend >= 0) {
    const auto positive = static_cast<std::uint64_t>(addend);
    if (base > std::numeric_limits<std::uint64_t>::max() - positive) throw LoaderError("relocation value overflow");
    return base + positive;
  }
  const auto negative = static_cast<std::uint64_t>(-(addend + 1)) + 1;
  if (base < negative) throw LoaderError("relocation value underflow");
  return base - negative;
}

}  // namespace

std::uint64_t LoadedImage::address_of(std::uint64_t virtual_address) const {
  if (virtual_address < lowest_virtual_address || virtual_address - lowest_virtual_address >= memory.size()) {
    throw LoaderError("guest virtual address is outside loaded image");
  }
  if (guest_base > std::numeric_limits<std::uint64_t>::max() - (virtual_address - lowest_virtual_address)) throw LoaderError("guest address overflow");
  return guest_base + (virtual_address - lowest_virtual_address);
}

std::uint64_t LoadedImage::read_u64(std::uint64_t guest_address) const {
  if (guest_address < guest_base) throw LoaderError("guest read precedes image");
  const auto offset = guest_address - guest_base;
  if (offset > memory.size() || memory.size() - static_cast<std::size_t>(offset) < 8) throw LoaderError("guest read exceeds image");
  std::uint64_t value = 0;
  for (unsigned i = 0; i < 8; ++i) value |= static_cast<std::uint64_t>(memory[static_cast<std::size_t>(offset) + i]) << (i * 8);
  return value;
}

LoadedImage load_elf64_image(const std::vector<std::uint8_t>& file, const LoadOptions& options) {
  if (file.size() < 64 || file[0] != 0x7f || file[1] != 'E' || file[2] != 'L' || file[3] != 'F') throw LoaderError("not an ELF file");
  if (file[4] != 2 || file[5] != 1 || file[6] != 1) throw LoaderError("only little-endian ELF64 version 1 is supported");
  const auto type = u16(file, 16);
  const auto machine = u16(file, 18);
  if (type != ET_DYN) throw LoaderError("only ET_DYN shared objects are supported by this loader");
  Abi abi = Abi::unknown;
  if (machine == EM_AARCH64) abi = Abi::arm64;
  else if (machine == EM_X86_64) abi = Abi::x86_64;
  else throw LoaderError("ELF machine is not supported by the guest loader");

  const auto entry = u64(file, 24);
  const auto phoff = u64(file, 32);
  const auto phentsize = u16(file, 54);
  const auto phnum = u16(file, 56);
  if (phentsize != 56 || phnum == 0 || phnum > 4096) throw LoaderError("invalid ELF64 program-header table");
  bounds(file, phoff, static_cast<std::uint64_t>(phentsize) * phnum, "program-header table");

  std::vector<ProgramHeader> headers;
  std::uint64_t min_vaddr = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t max_vaddr = 0;
  std::optional<ProgramHeader> dynamic;
  for (std::uint16_t i = 0; i < phnum; ++i) {
    const auto p = static_cast<std::size_t>(phoff + static_cast<std::uint64_t>(i) * phentsize);
    ProgramHeader h{u32(file, p), u32(file, p + 4), u64(file, p + 8), u64(file, p + 16), u64(file, p + 32), u64(file, p + 40), u64(file, p + 48)};
    if (h.filesz > h.memsz) throw LoaderError("ELF segment file size exceeds memory size");
    bounds(file, h.offset, h.filesz, "program segment");
    if (h.type == PT_LOAD) {
      if (h.align != 0 && (h.align & (h.align - 1)) != 0) throw LoaderError("PT_LOAD alignment is not a power of two");
      min_vaddr = std::min(min_vaddr, align_down(h.vaddr, 0x1000));
      if (h.vaddr > std::numeric_limits<std::uint64_t>::max() - h.memsz) throw LoaderError("PT_LOAD virtual address overflow");
      max_vaddr = std::max(max_vaddr, h.vaddr + h.memsz);
    } else if (h.type == PT_DYNAMIC) dynamic = h;
    headers.push_back(h);
  }
  if (min_vaddr == std::numeric_limits<std::uint64_t>::max() || max_vaddr <= min_vaddr) throw LoaderError("ELF has no usable PT_LOAD segments");
  max_vaddr = align_up(max_vaddr, 0x1000);
  const auto image_size = max_vaddr - min_vaddr;
  if (image_size > options.max_image_bytes || image_size > std::numeric_limits<std::size_t>::max()) throw LoaderError("ELF image exceeds configured memory limit");
  if ((options.guest_base & 0xfffU) != 0 || options.guest_base < min_vaddr) throw LoaderError("guest base must be page aligned and not precede the ELF load address");
  if (options.guest_base > std::numeric_limits<std::uint64_t>::max() - image_size) throw LoaderError("guest image address range overflows");

  LoadedImage image;
  image.abi = abi;
  image.guest_base = options.guest_base;
  image.lowest_virtual_address = min_vaddr;
  image.guest_load_bias = options.guest_base - min_vaddr;
  image.entry_point = entry == 0 ? 0 : add_signed(image.guest_load_bias, static_cast<std::int64_t>(entry));
  image.memory.resize(static_cast<std::size_t>(image_size), 0);
  for (const auto& h : headers) {
    if (h.type != PT_LOAD) continue;
    const auto target = h.vaddr - min_vaddr;
    if (target > image.memory.size() || h.memsz > image.memory.size() - static_cast<std::size_t>(target)) throw LoaderError("PT_LOAD range exceeds mapped guest image");
    std::copy_n(file.begin() + static_cast<std::ptrdiff_t>(h.offset), static_cast<std::size_t>(h.filesz),
                image.memory.begin() + static_cast<std::ptrdiff_t>(target));
  }

  if (!dynamic) return image; // static/no-dynamic-table ET_DYN image.
  if (dynamic->filesz == 0 || dynamic->filesz % 16 != 0) throw LoaderError("invalid PT_DYNAMIC size");
  if (dynamic->vaddr < min_vaddr || dynamic->vaddr - min_vaddr > image.memory.size() ||
      dynamic->memsz > image.memory.size() - static_cast<std::size_t>(dynamic->vaddr - min_vaddr)) throw LoaderError("PT_DYNAMIC lies outside mapped image");

  std::map<std::int64_t, std::vector<std::uint64_t>> tags;
  const auto dyn_off = static_cast<std::size_t>(dynamic->vaddr - min_vaddr);
  bool terminated = false;
  for (std::uint64_t off = 0; off + 16 <= dynamic->filesz; off += 16) {
    const auto pos = dyn_off + static_cast<std::size_t>(off);
    const auto tag = static_cast<std::int64_t>(u64(image.memory, pos));
    const auto value = u64(image.memory, pos + 8);
    if (tag == DT_NULL) { terminated = true; break; }
    tags[tag].push_back(value);
  }
  if (!terminated) throw LoaderError("PT_DYNAMIC is missing DT_NULL terminator");
  auto tag_one = [&](std::int64_t tag, bool required = false) -> std::uint64_t {
    const auto it = tags.find(tag);
    if (it == tags.end() || it->second.empty()) {
      if (required) throw LoaderError("required dynamic tag is missing: " + std::to_string(tag));
      return 0;
    }
    return it->second.front();
  };
  auto mapped_offset = [&](std::uint64_t vaddr, std::uint64_t size, const char* what) -> std::size_t {
    if (vaddr < min_vaddr || vaddr - min_vaddr > image.memory.size() || size > image.memory.size() - static_cast<std::size_t>(vaddr - min_vaddr)) throw LoaderError(std::string(what) + " lies outside mapped guest image");
    return static_cast<std::size_t>(vaddr - min_vaddr);
  };
  const auto strtab_addr = tag_one(DT_STRTAB, tags.contains(DT_NEEDED) || tags.contains(DT_SONAME));
  const auto strsz = tag_one(DT_STRSZ, tags.contains(DT_NEEDED) || tags.contains(DT_SONAME));
  std::size_t strtab_off = 0;
  if (strsz != 0) strtab_off = mapped_offset(strtab_addr, strsz, "dynamic string table");
  auto dyn_string = [&](std::uint64_t index) -> std::string {
    if (index >= strsz) throw LoaderError("dynamic string index exceeds DT_STRSZ");
    const auto start = strtab_off + static_cast<std::size_t>(index);
    const auto end_limit = strtab_off + static_cast<std::size_t>(strsz);
    auto end = start;
    while (end < end_limit && image.memory[end] != 0) ++end;
    if (end == end_limit) throw LoaderError("unterminated dynamic string");
    return std::string(reinterpret_cast<const char*>(image.memory.data() + start), end - start);
  };
  for (const auto needed : tags[DT_NEEDED]) image.needed_libraries.push_back(dyn_string(needed));
  if (tags.contains(DT_SONAME)) image.soname = dyn_string(tag_one(DT_SONAME));

  std::vector<Rela> relas;
  auto read_rela_table = [&](std::uint64_t addr, std::uint64_t size, std::uint64_t ent, const char* name) {
    if (size == 0) return;
    if (ent != 24 || size % ent != 0) throw LoaderError(std::string("invalid ") + name + " entry size");
    const auto start = mapped_offset(addr, size, name);
    for (std::uint64_t off = 0; off < size; off += 24) {
      const auto p = start + static_cast<std::size_t>(off);
      relas.push_back(Rela{u64(image.memory, p), u64(image.memory, p + 8), static_cast<std::int64_t>(u64(image.memory, p + 16))});
    }
  };
  if (tags.contains(DT_REL) || tags.contains(DT_RELSZ)) throw LoaderError("DT_REL relocations are not supported; ELF64 Android objects should use RELA");
  if (tags.contains(DT_TEXTREL)) throw LoaderError("text relocations are rejected by policy");
  read_rela_table(tag_one(DT_RELA), tag_one(DT_RELASZ), tag_one(DT_RELAENT, tags.contains(DT_RELASZ)), "DT_RELA");
  if (tags.contains(DT_JMPREL)) {
    if (tag_one(DT_PLTREL) != static_cast<std::uint64_t>(DT_RELA)) throw LoaderError("PLT relocations are not RELA");
    read_rela_table(tag_one(DT_JMPREL), tag_one(DT_PLTRELSZ), tag_one(DT_RELAENT), "DT_JMPREL");
  }

  const auto symtab = tag_one(DT_SYMTAB, !relas.empty());
  const auto syment = tag_one(DT_SYMENT, !relas.empty());
  if (!relas.empty() && syment != 24) throw LoaderError("invalid DT_SYMENT size");
  std::set<std::uint32_t> symbol_indexes;
  for (const auto& rela : relas) {
    const auto symbol_index = static_cast<std::uint32_t>(rela.info >> 32);
    if (symbol_index != 0) symbol_indexes.insert(symbol_index);
  }
  std::map<std::uint32_t, std::string> symbol_names;
  std::map<std::uint32_t, std::uint64_t> symbol_values;
  for (const auto index : symbol_indexes) {
    if (index > image.memory.size() / 24) throw LoaderError("dynamic symbol index is unreasonable");
    const auto off = mapped_offset(symtab + static_cast<std::uint64_t>(index) * 24, 24, "dynamic symbol");
    const auto name_idx = u32(image.memory, off);
    const auto info = image.memory[off + 4];
    const auto shndx = u16(image.memory, off + 6);
    const auto value = u64(image.memory, off + 8);
    const auto name = dyn_string(name_idx);
    symbol_names[index] = name;
    if (shndx == 0xfff1U) { // SHN_ABS
      symbol_values[index] = value;
    } else if (shndx != 0) {
      symbol_values[index] = add_signed(image.guest_load_bias, static_cast<std::int64_t>(value));
    } else {
      std::optional<std::uint64_t> resolved;
      if (options.resolve_symbol) resolved = options.resolve_symbol(name);
      if (!resolved && (info >> 4) == 2 && options.allow_unresolved_weak_symbols) resolved = 0;
      if (!resolved) image.unresolved_symbols.push_back(name);
      else symbol_values[index] = *resolved;
    }
  }

  for (const auto& rela : relas) {
    const auto type_id = static_cast<std::uint32_t>(rela.info & 0xffffffffU);
    const auto symbol_index = static_cast<std::uint32_t>(rela.info >> 32);
    std::uint64_t value = 0;
    const bool aarch64 = machine == EM_AARCH64;
    if ((aarch64 && type_id == 0) || (!aarch64 && type_id == 0)) continue;
    const bool relative = (aarch64 && type_id == 1027) || (!aarch64 && type_id == 8);
    const bool absolute = (aarch64 && type_id == 257) || (!aarch64 && type_id == 1);
    const bool glob_or_jump = (aarch64 && (type_id == 1025 || type_id == 1026)) || (!aarch64 && (type_id == 6 || type_id == 7));
    if (relative) {
      if (symbol_index != 0) throw LoaderError("RELATIVE relocation unexpectedly references a symbol");
      value = add_signed(image.guest_load_bias, rela.addend);
    } else if (absolute || glob_or_jump) {
      if (symbol_index == 0) value = add_signed(0, rela.addend);
      else {
        const auto it = symbol_values.find(symbol_index);
        if (it == symbol_values.end()) throw LoaderError("unresolved ELF symbol: " + symbol_names[symbol_index]);
        value = add_signed(it->second, rela.addend);
      }
    } else {
      throw LoaderError("unsupported ELF relocation type " + std::to_string(type_id));
    }
    const auto target = mapped_offset(rela.offset, 8, "relocation target");
    for (unsigned byte = 0; byte < 8; ++byte) image.memory[target + byte] = static_cast<std::uint8_t>((value >> (byte * 8)) & 0xffU);
    ++image.relocations_applied;
  }
  return image;
}

}  // namespace atl::elf
