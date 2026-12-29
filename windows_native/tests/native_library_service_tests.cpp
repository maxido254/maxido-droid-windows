#include "atl/native_library_service.h"

#include "atl/apk_inspector.h"
#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace {
void require(bool value, const char* message) {
  if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
void put16(std::vector<std::uint8_t>& b, std::uint16_t v) {
  b.push_back(static_cast<std::uint8_t>(v)); b.push_back(static_cast<std::uint8_t>(v >> 8));
}
void put32(std::vector<std::uint8_t>& b, std::uint32_t v) {
  for (unsigned i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (i * 8)));
}
void set32(std::vector<std::uint8_t>& b, std::size_t p, std::uint32_t v) {
  for (unsigned i = 0; i < 4; ++i) b.at(p + i) = static_cast<std::uint8_t>(v >> (i * 8));
}
void set64(std::vector<std::uint8_t>& b, std::size_t p, std::uint64_t v) {
  for (unsigned i = 0; i < 8; ++i) b.at(p + i) = static_cast<std::uint8_t>(v >> (i * 8));
}

std::vector<std::uint8_t> make_manifest() {
  const std::vector<std::string> strings{"manifest", "package", "com.example.native"};
  std::vector<std::uint8_t> string_data;
  std::vector<std::uint32_t> offsets;
  for (const auto& value : strings) {
    offsets.push_back(static_cast<std::uint32_t>(string_data.size()));
    string_data.push_back(static_cast<std::uint8_t>(value.size()));
    string_data.push_back(static_cast<std::uint8_t>(value.size()));
    string_data.insert(string_data.end(), value.begin(), value.end());
    string_data.push_back(0);
  }
  std::vector<std::uint8_t> pool;
  put16(pool, 1); put16(pool, 28);
  put32(pool, static_cast<std::uint32_t>(28 + offsets.size() * 4 + string_data.size()));
  put32(pool, static_cast<std::uint32_t>(strings.size())); put32(pool, 0);
  put32(pool, 0x100); put32(pool, static_cast<std::uint32_t>(28 + offsets.size() * 4)); put32(pool, 0);
  for (const auto offset : offsets) put32(pool, offset);
  pool.insert(pool.end(), string_data.begin(), string_data.end());

  std::vector<std::uint8_t> start;
  put16(start, 0x0102); put16(start, 16); put32(start, 56);
  put32(start, 1); put32(start, 0xffffffffU); put32(start, 0xffffffffU); put32(start, 0);
  put16(start, 20); put16(start, 20); put16(start, 1); put16(start, 0); put16(start, 0); put16(start, 0);
  put32(start, 0xffffffffU); put32(start, 1); put32(start, 2);
  put16(start, 8); start.push_back(0); start.push_back(0x03); put32(start, 2);

  std::vector<std::uint8_t> end;
  put16(end, 0x0103); put16(end, 16); put32(end, 24);
  put32(end, 1); put32(end, 0xffffffffU); put32(end, 0xffffffffU); put32(end, 0);

  std::vector<std::uint8_t> xml;
  put16(xml, 0x0003); put16(xml, 8); put32(xml, 0);
  xml.insert(xml.end(), pool.begin(), pool.end());
  xml.insert(xml.end(), start.begin(), start.end());
  xml.insert(xml.end(), end.begin(), end.end());
  set32(xml, 4, static_cast<std::uint32_t>(xml.size()));
  return xml;
}

std::vector<std::uint8_t> make_arm64_elf() {
  std::vector<std::uint8_t> b(0x200, 0);
  b[0] = 0x7f; b[1] = 'E'; b[2] = 'L'; b[3] = 'F'; b[4] = 2; b[5] = 1; b[6] = 1;
  b[16] = 3; b[18] = 183; b[20] = 1;
  set64(b, 32, 64); b[52] = 64; b[54] = 56; b[56] = 2;
  set32(b, 64, 1); set32(b, 68, 5); // PT_LOAD R-X
  set64(b, 72, 0); set64(b, 80, 0x1000); set64(b, 88, 0x1000);
  set64(b, 96, 0x200); set64(b, 104, 0x200); set64(b, 112, 0x1000);
  set32(b, 120, 2); set32(b, 124, 6); // PT_DYNAMIC RW
  set64(b, 128, 0x100); set64(b, 136, 0x1100); set64(b, 144, 0);
  set64(b, 152, 80); set64(b, 160, 80); set64(b, 168, 8);
  auto dyn = [&](std::size_t p, std::uint64_t tag, std::uint64_t value) {
    for (unsigned i = 0; i < 8; ++i) { b[p + i] = static_cast<std::uint8_t>(tag >> (i * 8)); b[p + 8 + i] = static_cast<std::uint8_t>(value >> (i * 8)); }
  };
  dyn(0x100, 5, 0x1180); dyn(0x110, 10, 19); dyn(0x120, 1, 1); dyn(0x130, 14, 9); dyn(0x140, 0, 0);
  const std::string str("\0libc.so\0libfoo.so\0", 19);
  std::copy(str.begin(), str.end(), b.begin() + 0x180);
  return b;
}

struct Entry { std::string name; std::vector<std::uint8_t> bytes; };
std::vector<std::uint8_t> make_zip(const std::vector<Entry>& entries) {
  struct Central { Entry entry; std::uint32_t crc; std::uint32_t offset; };
  std::vector<std::uint8_t> out;
  std::vector<Central> central;
  for (const auto& entry : entries) {
    const auto crc = static_cast<std::uint32_t>(crc32(0, entry.bytes.data(), static_cast<uInt>(entry.bytes.size())));
    const auto offset = static_cast<std::uint32_t>(out.size());
    put32(out, 0x04034b50); put16(out, 20); put16(out, 0); put16(out, 0); put16(out, 0); put16(out, 0);
    put32(out, crc); put32(out, static_cast<std::uint32_t>(entry.bytes.size()));
    put32(out, static_cast<std::uint32_t>(entry.bytes.size()));
    put16(out, static_cast<std::uint16_t>(entry.name.size())); put16(out, 0);
    out.insert(out.end(), entry.name.begin(), entry.name.end());
    out.insert(out.end(), entry.bytes.begin(), entry.bytes.end());
    central.push_back(Central{entry, crc, offset});
  }
  const auto central_offset = static_cast<std::uint32_t>(out.size());
  for (const auto& item : central) {
    put32(out, 0x02014b50); put16(out, 20); put16(out, 20); put16(out, 0); put16(out, 0); put16(out, 0); put16(out, 0);
    put32(out, item.crc); put32(out, static_cast<std::uint32_t>(item.entry.bytes.size()));
    put32(out, static_cast<std::uint32_t>(item.entry.bytes.size()));
    put16(out, static_cast<std::uint16_t>(item.entry.name.size())); put16(out, 0); put16(out, 0);
    put16(out, 0); put16(out, 0); put32(out, 0); put32(out, item.offset);
    out.insert(out.end(), item.entry.name.begin(), item.entry.name.end());
  }
  const auto central_size = static_cast<std::uint32_t>(out.size()) - central_offset;
  put32(out, 0x06054b50); put16(out, 0); put16(out, 0);
  put16(out, static_cast<std::uint16_t>(central.size())); put16(out, static_cast<std::uint16_t>(central.size()));
  put32(out, central_size); put32(out, central_offset); put16(out, 0);
  return out;
}

std::filesystem::path write_apk(const std::filesystem::path& path, std::vector<Entry> extra = {}) {
  std::vector<Entry> entries{{"AndroidManifest.xml", make_manifest()}};
  for (auto& item : extra) entries.push_back(std::move(item));
  const auto bytes = make_zip(entries);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  require(static_cast<bool>(out), "write native library APK fixture");
  return path;
}
}  // namespace

int main() {
  const auto root = std::filesystem::temp_directory_path() / "atl-native-library-service-tests";
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
  std::filesystem::create_directories(root, ec);
  require(!ec, "create fixture root");

  const auto elf = make_arm64_elf();
  const auto apk_path = write_apk(root / "valid.apk", {{"lib/arm64-v8a/libfoo.so", elf}});
  atl::android::AppSandbox sandbox(root / "data", "com.example.native");
  require(atl::android::NativeLibraryService::valid_library_file_name("libfoo.so"), "valid library filename");
  require(!atl::android::NativeLibraryService::valid_library_file_name("../libfoo.so"), "traversal library filename rejected");
  require(!atl::android::NativeLibraryService::valid_library_file_name("foo.dll"), "non-Android library name rejected");

  const auto result = atl::android::NativeLibraryService::install_from_apk(
      apk_path, sandbox, {atl::elf::Abi::x86_64, atl::elf::Abi::arm64});
  require(result.selected_abi == atl::elf::Abi::arm64, "first available preferred ABI selected");
  require(result.libraries.size() == 1, "one library extracted");
  require(result.libraries[0].soname == "libfoo.so", "SONAME preserved");
  require(std::filesystem::is_regular_file(result.libraries[0].installed_path), "library written to private sandbox");
  require(sandbox.read_file("lib/arm64-v8a/libfoo.so") == elf, "library bytes preserved exactly");
  require(result.external_dependencies.size() == 1 && result.external_dependencies[0] == "libc.so",
          "unbundled dependency reported for later Android linker resolution");

  const auto mismatch_apk = write_apk(root / "mismatch.apk", {{"lib/x86_64/libbad.so", elf}});
  atl::android::AppSandbox mismatch_sandbox(root / "data", "com.example.native");
  bool rejected = false;
  try {
    (void)atl::android::NativeLibraryService::install_from_apk(
        mismatch_apk, mismatch_sandbox, {atl::elf::Abi::x86_64});
  } catch (const atl::android::NativeLibraryError&) { rejected = true; }
  require(rejected, "ELF ABI mismatch rejected");
  require(!std::filesystem::exists(mismatch_sandbox.resolve("lib/x86_64/libbad.so")),
          "mismatched library not written");

  atl::android::AppSandbox wrong_package(root / "other-data", "com.example.other");
  rejected = false;
  try {
    (void)atl::android::NativeLibraryService::install_from_apk(
        apk_path, wrong_package, {atl::elf::Abi::arm64});
  } catch (const atl::android::NativeLibraryError&) { rejected = true; }
  require(rejected, "package/sandbox mismatch rejected");

  std::filesystem::remove_all(root, ec);
  std::puts("PASS: ABI selection, ELF verification, transactional native library extraction and dependency reporting");
  return 0;
}
