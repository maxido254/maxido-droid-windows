#include "atl/elf_inspector.h"

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char* message) {
  if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
void put16(std::vector<std::uint8_t>& b, std::size_t p, std::uint16_t v) {
  b.at(p) = static_cast<std::uint8_t>(v); b.at(p + 1) = static_cast<std::uint8_t>(v >> 8);
}
void put32(std::vector<std::uint8_t>& b, std::size_t p, std::uint32_t v) {
  for (unsigned i = 0; i < 4; ++i) b.at(p + i) = static_cast<std::uint8_t>(v >> (i * 8));
}
void put64(std::vector<std::uint8_t>& b, std::size_t p, std::uint64_t v) {
  put32(b, p, static_cast<std::uint32_t>(v)); put32(b, p + 4, static_cast<std::uint32_t>(v >> 32));
}
void dynamic64(std::vector<std::uint8_t>& b, std::size_t p, std::uint64_t tag, std::uint64_t value) {
  put64(b, p, tag); put64(b, p + 8, value);
}
std::vector<std::uint8_t> make_arm64_so() {
  std::vector<std::uint8_t> b(512, 0);
  b[0] = 0x7f; b[1] = 'E'; b[2] = 'L'; b[3] = 'F';
  b[4] = 2; b[5] = 1; b[6] = 1;
  put16(b, 16, 3);      // ET_DYN
  put16(b, 18, 183);    // EM_AARCH64
  put32(b, 20, 1);
  put64(b, 32, 64);     // e_phoff
  put16(b, 52, 64);     // e_ehsize
  put16(b, 54, 56);     // e_phentsize
  put16(b, 56, 2);      // e_phnum
  // PT_LOAD: maps the complete test image at virtual address 0x1000.
  put32(b, 64, 1); put32(b, 68, 5);
  put64(b, 72, 0); put64(b, 80, 0x1000); put64(b, 88, 0);
  put64(b, 96, b.size()); put64(b, 104, b.size()); put64(b, 112, 0x1000);
  // PT_DYNAMIC at file offset 0x100 / virtual address 0x1100.
  put32(b, 120, 2); put32(b, 124, 4);
  put64(b, 128, 0x100); put64(b, 136, 0x1100); put64(b, 144, 0);
  put64(b, 152, 80); put64(b, 160, 80); put64(b, 168, 8);
  dynamic64(b, 0x100, 5, 0x1180);   // DT_STRTAB
  dynamic64(b, 0x110, 10, 20);      // DT_STRSZ
  dynamic64(b, 0x120, 1, 1);       // DT_NEEDED -> libc.so
  dynamic64(b, 0x130, 14, 9);     // DT_SONAME -> libfoo.so
  dynamic64(b, 0x140, 0, 0);       // DT_NULL
  const std::string strings("\0libc.so\0libfoo.so\0", 19);
  for (std::size_t i = 0; i < strings.size(); ++i) b[0x180 + i] = static_cast<std::uint8_t>(strings[i]);
  return b;
}
}  // namespace

int main() {
  const auto info = atl::elf::inspect_elf_bytes(make_arm64_so());
  require(info.bitness == 64, "ELF64 bitness");
  require(info.abi == atl::elf::Abi::arm64, "AArch64 ABI detection");
  require(info.position_independent && info.load_segments.size() == 1, "ET_DYN load segment metadata");
  require(info.soname == "libfoo.so", "DT_SONAME parsing");
  require(info.needed_libraries.size() == 1 && info.needed_libraries[0] == "libc.so", "DT_NEEDED parsing");
  require(std::string(atl::elf::abi_name(info.abi)) == "arm64-v8a", "Android ABI naming");

  auto invalid = make_arm64_so(); invalid[0] = 0;
  bool rejected = false;
  try { (void)atl::elf::inspect_elf_bytes(invalid); } catch (const atl::elf::ElfError&) { rejected = true; }
  require(rejected, "invalid ELF magic rejected");
  invalid = make_arm64_so(); put64(invalid, 32, 0xfffffffffffffff0ULL);
  rejected = false;
  try { (void)atl::elf::inspect_elf_bytes(invalid); } catch (const atl::elf::ElfError&) { rejected = true; }
  require(rejected, "out-of-range program header table rejected");
  invalid = make_arm64_so(); put64(invalid, 0x100, 5); // DT_STRTAB points to zero, with no matching valid table.
  put64(invalid, 0x108, 0x900000);
  rejected = false;
  try { (void)atl::elf::inspect_elf_bytes(invalid); } catch (const atl::elf::ElfError&) { rejected = true; }
  require(rejected, "unmapped dynamic string table rejected");

  std::puts("PASS: ELF headers, Android ABI, PT_LOAD, DT_NEEDED and DT_SONAME validation");
  return 0;
}
