#include "atl/apk_inspector.h"
#include "atl/apk_asset_service.h"
#include "atl/package_manager.h"

#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

void require(bool condition, const char* message) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
  }
}

void put16(std::vector<std::uint8_t>& b, std::uint16_t v) {
  b.push_back(static_cast<std::uint8_t>(v));
  b.push_back(static_cast<std::uint8_t>(v >> 8));
}
void put32(std::vector<std::uint8_t>& b, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void set32(std::vector<std::uint8_t>& b, std::size_t p, std::uint32_t v) {
  for (std::size_t i = 0; i < 4; ++i) b.at(p + i) = static_cast<std::uint8_t>(v >> (8 * i));
}

using StringMap = std::map<std::string, std::uint32_t>;

void append_len8(std::vector<std::uint8_t>& out, std::size_t length) {
  require(length < 128, "test fixture string length fits one byte");
  out.push_back(static_cast<std::uint8_t>(length));
}

std::vector<std::uint8_t> make_string_pool(const std::vector<std::string>& strings, StringMap& indices, bool utf8) {
  std::vector<std::uint8_t> string_data;
  std::vector<std::uint32_t> offsets;
  for (std::size_t i = 0; i < strings.size(); ++i) {
    indices[strings[i]] = static_cast<std::uint32_t>(i);
    offsets.push_back(static_cast<std::uint32_t>(string_data.size()));
    if (utf8) {
      append_len8(string_data, strings[i].size());
      append_len8(string_data, strings[i].size());
      string_data.insert(string_data.end(), strings[i].begin(), strings[i].end());
      string_data.push_back(0);
    } else {
      put16(string_data, static_cast<std::uint16_t>(strings[i].size()));
      for (const char ch : strings[i]) put16(string_data, static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
      put16(string_data, 0);
    }
  }
  std::vector<std::uint8_t> chunk;
  put16(chunk, 0x0001);  // RES_STRING_POOL_TYPE
  put16(chunk, 28);
  put32(chunk, static_cast<std::uint32_t>(28 + offsets.size() * 4 + string_data.size()));
  put32(chunk, static_cast<std::uint32_t>(strings.size()));
  put32(chunk, 0);
  put32(chunk, utf8 ? 0x100 : 0);  // UTF-8 or UTF-16
  put32(chunk, static_cast<std::uint32_t>(28 + offsets.size() * 4));
  put32(chunk, 0);
  for (const auto offset : offsets) put32(chunk, offset);
  chunk.insert(chunk.end(), string_data.begin(), string_data.end());
  return chunk;
}

struct Attr { std::string name; std::string value; bool integer = false; std::uint32_t number = 0; };

std::vector<std::uint8_t> start_element(const StringMap& ids, const std::string& tag,
                                        const std::vector<Attr>& attrs) {
  std::vector<std::uint8_t> chunk;
  const auto size = static_cast<std::uint32_t>(36 + attrs.size() * 20);
  put16(chunk, 0x0102); put16(chunk, 16); put32(chunk, size);
  put32(chunk, 1); put32(chunk, 0xFFFFFFFFU);  // line, comment
  put32(chunk, 0xFFFFFFFFU); put32(chunk, ids.at(tag));
  put16(chunk, 20); put16(chunk, 20); put16(chunk, static_cast<std::uint16_t>(attrs.size()));
  put16(chunk, 0); put16(chunk, 0); put16(chunk, 0);
  for (const auto& attr : attrs) {
    const bool android_attr = attr.name == "name" || attr.name == "minSdkVersion" ||
                              attr.name == "targetSdkVersion" || attr.name == "label" ||
                              attr.name == "targetActivity" || attr.name == "versionCode" ||
                              attr.name == "versionName";
    put32(chunk, android_attr ? ids.at("http://schemas.android.com/apk/res/android") : 0xFFFFFFFFU);
    put32(chunk, ids.at(attr.name));
    put32(chunk, attr.integer ? 0xFFFFFFFFU : ids.at(attr.value));
    put16(chunk, 8); chunk.push_back(0);
    chunk.push_back(attr.integer ? 0x10 : 0x03);
    put32(chunk, attr.integer ? attr.number : ids.at(attr.value));
  }
  return chunk;
}

std::vector<std::uint8_t> end_element(const StringMap& ids, const std::string& tag) {
  std::vector<std::uint8_t> chunk;
  put16(chunk, 0x0103); put16(chunk, 16); put32(chunk, 24);
  put32(chunk, 1); put32(chunk, 0xFFFFFFFFU);
  put32(chunk, 0xFFFFFFFFU); put32(chunk, ids.at(tag));
  return chunk;
}

std::vector<std::uint8_t> make_manifest(bool utf8 = true) {
  const std::vector<std::string> strings = {
    "manifest", "package", "com.example.demo", "uses-sdk", "minSdkVersion", "targetSdkVersion",
    "application", "label", "Example App", "activity", "name", ".MainActivity", "intent-filter",
    "action", "android.intent.action.MAIN", "category", "android.intent.category.LAUNCHER",
    "uses-permission", "android.permission.INTERNET", "http://schemas.android.com/apk/res/android",
    "versionCode", "versionName", "1.2.3"
  };
  StringMap ids;
  auto pool = make_string_pool(strings, ids, utf8);
  std::vector<std::uint8_t> xml;
  put16(xml, 0x0003); put16(xml, 8); put32(xml, 0);  // XML root; size patched below.
  xml.insert(xml.end(), pool.begin(), pool.end());
  auto add = [&](std::vector<std::uint8_t> chunk) { xml.insert(xml.end(), chunk.begin(), chunk.end()); };
  add(start_element(ids, "manifest", {{"package", "com.example.demo"},
                                       {"versionCode", "", true, 12},
                                       {"versionName", "1.2.3"}}));
  add(start_element(ids, "uses-sdk", {{"minSdkVersion", "", true, 23}, {"targetSdkVersion", "", true, 35}}));
  add(end_element(ids, "uses-sdk"));
  add(start_element(ids, "uses-permission", {{"name", "android.permission.INTERNET"}}));
  add(end_element(ids, "uses-permission"));
  add(start_element(ids, "application", {{"label", "Example App"}}));
  add(start_element(ids, "activity", {{"name", ".MainActivity"}}));
  add(start_element(ids, "intent-filter", {}));
  add(start_element(ids, "action", {{"name", "android.intent.action.MAIN"}}));
  add(end_element(ids, "action"));
  add(start_element(ids, "category", {{"name", "android.intent.category.LAUNCHER"}}));
  add(end_element(ids, "category"));
  add(end_element(ids, "intent-filter"));
  add(end_element(ids, "activity"));
  add(end_element(ids, "application"));
  add(end_element(ids, "manifest"));
  set32(xml, 4, static_cast<std::uint32_t>(xml.size()));
  return xml;
}

void set16(std::vector<std::uint8_t>& b, std::size_t p, std::uint16_t v) {
  b.at(p) = static_cast<std::uint8_t>(v);
  b.at(p + 1) = static_cast<std::uint8_t>(v >> 8);
}

std::vector<std::uint8_t> make_valid_dex(bool version_41 = false) {
  const std::uint32_t header_size = version_41 ? 120U : 112U;
  std::vector<std::uint8_t> dex(header_size + 16U, 0);
  const char magic[] = {'d', 'e', 'x', '\n', '0', static_cast<char>(version_41 ? '4' : '3'), static_cast<char>(version_41 ? '1' : '9'), 0};
  std::copy(std::begin(magic), std::end(magic), dex.begin());
  set32(dex, 32, static_cast<std::uint32_t>(dex.size()));
  set32(dex, 36, header_size);
  set32(dex, 40, 0x12345678U);
  set32(dex, 52, header_size);  // map_off
  if (version_41) {
    set32(dex, 112, static_cast<std::uint32_t>(dex.size())); // container_size
    set32(dex, 116, 0); // header_offset
  } else {
    set32(dex, 104, 16);  // data_size
    set32(dex, 108, header_size); // data_off
  }
  set32(dex, header_size, 1);   // map_list.size
  set16(dex, header_size + 4, 0);   // TYPE_HEADER_ITEM
  set16(dex, header_size + 6, 0);
  set32(dex, header_size + 8, 1);
  set32(dex, 8, static_cast<std::uint32_t>(adler32(1, reinterpret_cast<const Bytef*>(dex.data() + 12),
                                                   static_cast<uInt>(dex.size() - 12))));
  return dex;
}

std::vector<std::uint8_t> make_two_logical_dex41() {
  std::vector<std::uint8_t> dex(272, 0);
  auto write_header = [&](std::size_t base, std::uint32_t logical_size) {
    const char magic[] = {'d', 'e', 'x', '\n', '0', '4', '1', 0};
    std::copy(std::begin(magic), std::end(magic), dex.begin() + static_cast<std::ptrdiff_t>(base));
    set32(dex, base + 32, logical_size);
    set32(dex, base + 36, 120);
    set32(dex, base + 40, 0x12345678U);
    set32(dex, base + 52, 256); // Shared map data is after both logical headers.
    set32(dex, base + 112, static_cast<std::uint32_t>(dex.size()));
    set32(dex, base + 116, static_cast<std::uint32_t>(base));
  };
  write_header(0, 128);
  write_header(128, 144);
  set32(dex, 256, 1);
  set16(dex, 260, 0);
  set16(dex, 262, 0);
  set32(dex, 264, 1);
  set32(dex, 8, static_cast<std::uint32_t>(adler32(1, reinterpret_cast<const Bytef*>(dex.data() + 12), 116)));
  set32(dex, 136, static_cast<std::uint32_t>(adler32(1, reinterpret_cast<const Bytef*>(dex.data() + 140), 132)));
  return dex;
}

std::vector<std::uint8_t> deflate_raw(const std::vector<std::uint8_t>& data) {
  z_stream stream{};
  require(deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK,
          "initialize raw deflate fixture");
  std::vector<std::uint8_t> output(compressBound(static_cast<uLong>(data.size())) + 32);
  stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(data.data()));
  stream.avail_in = static_cast<uInt>(data.size());
  stream.next_out = reinterpret_cast<Bytef*>(output.data());
  stream.avail_out = static_cast<uInt>(output.size());
  const int code = deflate(&stream, Z_FINISH);
  require(code == Z_STREAM_END, "deflate fixture stream");
  output.resize(stream.total_out);
  deflateEnd(&stream);
  return output;
}

struct FixtureEntry {
  std::string name;
  std::vector<std::uint8_t> data;
  bool deflate = false;
  bool data_descriptor = false;
};

std::vector<std::uint8_t> make_zip(const std::vector<FixtureEntry>& files) {
  std::vector<std::uint8_t> output;
  struct Central { FixtureEntry file; std::vector<std::uint8_t> compressed; std::uint32_t crc; std::uint32_t offset; };
  std::vector<Central> central;
  for (const auto& file : files) {
    Central item{file, file.deflate ? deflate_raw(file.data) : file.data,
                 static_cast<std::uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(file.data.data()),
                                                  static_cast<uInt>(file.data.size()))),
                 static_cast<std::uint32_t>(output.size())};
    const std::uint16_t flags = file.data_descriptor ? 0x0008U : 0U;
    put32(output, 0x04034b50); put16(output, 20); put16(output, flags);
    put16(output, file.deflate ? 8 : 0); put16(output, 0); put16(output, 0);
    put32(output, file.data_descriptor ? 0U : item.crc);
    put32(output, file.data_descriptor ? 0U : static_cast<std::uint32_t>(item.compressed.size()));
    put32(output, file.data_descriptor ? 0U : static_cast<std::uint32_t>(file.data.size()));
    put16(output, static_cast<std::uint16_t>(file.name.size())); put16(output, 0);
    output.insert(output.end(), file.name.begin(), file.name.end());
    output.insert(output.end(), item.compressed.begin(), item.compressed.end());
    if (file.data_descriptor) {
      put32(output, 0x08074b50U); // Optional data descriptor signature.
      put32(output, item.crc);
      put32(output, static_cast<std::uint32_t>(item.compressed.size()));
      put32(output, static_cast<std::uint32_t>(file.data.size()));
    }
    central.push_back(std::move(item));
  }
  const auto central_offset = static_cast<std::uint32_t>(output.size());
  for (const auto& item : central) {
    const std::uint16_t flags = item.file.data_descriptor ? 0x0008U : 0U;
    put32(output, 0x02014b50); put16(output, 20); put16(output, 20); put16(output, flags);
    put16(output, item.file.deflate ? 8 : 0); put16(output, 0); put16(output, 0);
    put32(output, item.crc); put32(output, static_cast<std::uint32_t>(item.compressed.size()));
    put32(output, static_cast<std::uint32_t>(item.file.data.size()));
    put16(output, static_cast<std::uint16_t>(item.file.name.size())); put16(output, 0);
    put16(output, 0); put16(output, 0); put16(output, 0); put32(output, 0);
    put32(output, item.offset);
    output.insert(output.end(), item.file.name.begin(), item.file.name.end());
  }
  const auto central_size = static_cast<std::uint32_t>(output.size()) - central_offset;
  put32(output, 0x06054b50); put16(output, 0); put16(output, 0);
  put16(output, static_cast<std::uint16_t>(central.size())); put16(output, static_cast<std::uint16_t>(central.size()));
  put32(output, central_size); put32(output, central_offset); put16(output, 0);
  return output;
}

std::filesystem::path write_fixture(const std::vector<std::uint8_t>& data, const char* name) {
  const auto path = std::filesystem::temp_directory_path() / name;
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  require(static_cast<bool>(out), "write temporary APK fixture");
  return path;
}

}  // namespace

int main() {
  const auto manifest = make_manifest();
  const auto dex = make_valid_dex();
  const std::vector<std::uint8_t> native{0x7F, 'E', 'L', 'F'};
  const auto zip = make_zip({
    {"AndroidManifest.xml", manifest, true, true},
    {"assets/config/settings.json", {'{', '"', 'o', 'k', '"', ':', 't', 'r', 'u', 'e', '}'}, true},
    {"classes.dex", dex, false},
    {"empty-deflated.bin", {}, true},
    {"lib/arm64-v8a/libsample.so", native, false},
    {"lib/x86_64/libsample.so", native, false}
  });
  const auto path = write_fixture(zip, "apk-runner-inspector-test.apk");
  const auto summary = atl::apk::inspect_apk(path);
  require(summary.package_name == "com.example.demo", "extract package name");
  require(summary.launchable_activities.size() == 1 &&
          summary.launchable_activities[0] == "com.example.demo.MainActivity", "extract launcher activity");
  require(summary.min_sdk && *summary.min_sdk == 23, "extract minimum SDK");
  require(summary.target_sdk && *summary.target_sdk == 35, "extract target SDK");
  require(summary.version_code && *summary.version_code == 12, "extract version code");
  require(summary.version_name == "1.2.3", "extract version name");
  require(summary.dex_files.size() == 1 && summary.dex_files[0] == "classes.dex", "validate DEX file");
  require(summary.native_libraries.size() == 2, "detect native ABIs");
  require(summary.permissions.size() == 1 && summary.permissions[0] == "android.permission.INTERNET", "extract permissions");
  atl::android::ApkAssetService assets(path, summary.package_name);
  const auto settings = assets.read_asset("config/settings.json");
  require(settings == std::vector<std::uint8_t>({'{', '"', 'o', 'k', '"', ':', 't', 'r', 'u', 'e', '}'}),
          "APK asset service reads validated assets/ entries");
  require(!atl::android::ApkAssetService::valid_asset_path("../escape") &&
          !atl::android::ApkAssetService::valid_asset_path("C:/Windows/system.ini") &&
          !atl::android::ApkAssetService::valid_asset_path("folder\\escape"),
          "APK asset service rejects traversal and host-rooted paths");
  bool missing_asset_rejected = false;
  try { (void)assets.read_asset("does-not-exist.txt"); }
  catch (const atl::android::AssetError&) { missing_asset_rejected = true; }
  require(missing_asset_rejected, "APK asset service rejects missing entries");
  const auto extracted_native = atl::apk::extract_apk_entry(path, "lib/arm64-v8a/libsample.so");
  require(extracted_native == native, "extract a validated native APK ZIP entry");
  bool missing_entry_rejected = false;
  try { (void)atl::apk::extract_apk_entry(path, "lib/arm64-v8a/not-present.so"); }
  catch (const atl::apk::ApkError&) { missing_entry_rejected = true; }
  require(missing_entry_rejected, "reject an APK entry that does not exist");

  const auto install_root = std::filesystem::temp_directory_path() / "apk-runner-staging-test";
  std::filesystem::remove_all(install_root);
  const auto staged = atl::apk::stage_apk(path, install_root);
  require(staged.summary.package_name == "com.example.demo", "stage validated APK package");
  require(std::filesystem::is_regular_file(staged.apk_path), "staged base.apk exists");
  require(std::filesystem::is_directory(staged.data_directory), "app-private data directory exists");
  require(std::filesystem::is_regular_file(staged.install_directory / "package.ini"), "package metadata exists");
  const auto staged_summary = atl::apk::inspect_apk(staged.apk_path);
  require(staged_summary.package_name == summary.package_name, "staged APK revalidates");
  const auto restaged = atl::apk::stage_apk(path, install_root);
  require(restaged.summary.package_name == "com.example.demo", "reinstall atomically replaces prior staging");
  const auto invalid_reinstall = write_fixture({0x01, 0x02, 0x03}, "apk-runner-staging-invalid.apk");
  bool invalid_reinstall_rejected = false;
  try { (void)atl::apk::stage_apk(invalid_reinstall, install_root); }
  catch (const atl::apk::ApkError&) { invalid_reinstall_rejected = true; }
  std::filesystem::remove(invalid_reinstall);
  require(invalid_reinstall_rejected, "reject invalid APK during package replacement");
  require(atl::apk::inspect_apk(restaged.apk_path).package_name == "com.example.demo",
          "failed reinstall leaves previous staged package intact");

  const auto manager_root = std::filesystem::temp_directory_path() / "apk-runner-package-manager-test";
  std::filesystem::remove_all(manager_root);
  atl::android::PackageManagerService package_manager(manager_root);
  const auto managed = package_manager.install(path);
  require(managed.info.package_name == "com.example.demo", "package manager installs and indexes APK");
  require(package_manager.get_package_info("com.example.demo").has_value(), "package manager query by package name");
  const auto launchers = package_manager.resolve_launcher("com.example.demo");
  require(launchers.size() == 1 && launchers[0].activity_name == "com.example.demo.MainActivity",
          "package manager resolves launcher activity");
  atl::android::PackageManagerService refreshed_manager(manager_root);
  require(refreshed_manager.installed_packages().size() == 1,
          "package manager reconstructs package catalogue from staged disk state");
  require(refreshed_manager.uninstall("com.example.demo"), "package manager uninstall removes staged application");
  require(!refreshed_manager.get_package_info("com.example.demo").has_value(),
          "package manager removes uninstalled package from catalogue");
  std::filesystem::remove_all(manager_root);

  bool unsafe_uninstall_rejected = false;
  try { (void)atl::apk::uninstall_staged_package("../escape", install_root); }
  catch (const atl::apk::ApkError&) { unsafe_uninstall_rejected = true; }
  require(unsafe_uninstall_rejected, "reject path traversal package identifier on uninstall");
  require(atl::apk::uninstall_staged_package("com.example.demo", install_root), "uninstall staged package");
  require(!std::filesystem::exists(install_root / "com.example.demo"), "uninstall removes package directory");
  std::filesystem::remove_all(install_root);
  std::filesystem::remove(path);

  const auto utf16_manifest = make_manifest(false);
  const auto utf16_zip = make_zip({
    {"AndroidManifest.xml", utf16_manifest, true},
    {"classes.dex", dex, false}
  });
  const auto utf16_path = write_fixture(utf16_zip, "apk-runner-inspector-utf16.apk");
  const auto utf16_summary = atl::apk::inspect_apk(utf16_path);
  std::filesystem::remove(utf16_path);
  require(utf16_summary.package_name == "com.example.demo", "decode UTF-16 Android string pools");

  const auto dex41 = make_valid_dex(true);
  const auto dex41_zip = make_zip({
    {"AndroidManifest.xml", manifest, true},
    {"classes.dex", dex41, false}
  });
  const auto dex41_path = write_fixture(dex41_zip, "apk-runner-inspector-dex41.apk");
  const auto dex41_summary = atl::apk::inspect_apk(dex41_path);
  std::filesystem::remove(dex41_path);
  require(dex41_summary.dex_files.size() == 1, "accept DEX 041's 120-byte container header");

  const auto dex41_container = make_two_logical_dex41();
  const auto dex41_container_zip = make_zip({
    {"AndroidManifest.xml", manifest, true},
    {"classes.dex", dex41_container, false}
  });
  const auto dex41_container_path = write_fixture(dex41_container_zip, "apk-runner-inspector-dex41-container.apk");
  const auto dex41_container_summary = atl::apk::inspect_apk(dex41_container_path);
  std::filesystem::remove(dex41_container_path);
  require(dex41_container_summary.dex_files.size() == 1, "walk DEX 041 logical headers in one container");

  // Central-directory sizes and CRC are authoritative; mutating a stored DEX
  // payload must be rejected before it can be treated as package content.
  auto corrupted = zip;
  bool located_dex = false;
  for (std::size_t p = 0; p + 30 < corrupted.size(); ++p) {
    if (corrupted[p] != 0x50 || corrupted[p + 1] != 0x4B ||
        corrupted[p + 2] != 0x03 || corrupted[p + 3] != 0x04) continue;
    const auto name_len = static_cast<std::size_t>(corrupted[p + 26] | (corrupted[p + 27] << 8));
    const auto extra_len = static_cast<std::size_t>(corrupted[p + 28] | (corrupted[p + 29] << 8));
    if (p + 30 + name_len + extra_len > corrupted.size()) continue;
    const std::string name(reinterpret_cast<const char*>(corrupted.data() + p + 30), name_len);
    if (name == "classes.dex") {
      corrupted[p + 30 + name_len + extra_len] ^= 0x01;
      located_dex = true;
      break;
    }
  }
  require(located_dex, "find DEX local ZIP entry in fixture");
  const auto crc_path = write_fixture(corrupted, "apk-runner-inspector-crc.apk");
  bool crc_rejected = false;
  try { (void)atl::apk::inspect_apk(crc_path); } catch (const atl::apk::ApkError&) { crc_rejected = true; }
  std::filesystem::remove(crc_path);
  require(crc_rejected, "reject an APK with a corrupted DEX CRC");

  const auto invalid_dex_zip = make_zip({
    {"AndroidManifest.xml", manifest, true},
    {"classes.dex", std::vector<std::uint8_t>{'n','o','t','d','e','x'}, false}
  });
  const auto invalid_dex_path = write_fixture(invalid_dex_zip, "apk-runner-inspector-bad-dex.apk");
  bool dex_rejected = false;
  try { (void)atl::apk::inspect_apk(invalid_dex_path); } catch (const atl::apk::ApkError&) { dex_rejected = true; }
  std::filesystem::remove(invalid_dex_path);
  require(dex_rejected, "reject an invalid DEX magic header");

  auto checksum_bad_dex = make_valid_dex();
  checksum_bad_dex[80] ^= 0x01;
  const auto checksum_bad_zip = make_zip({
    {"AndroidManifest.xml", manifest, true},
    {"classes.dex", checksum_bad_dex, false}
  });
  const auto checksum_bad_path = write_fixture(checksum_bad_zip, "apk-runner-inspector-bad-checksum.apk");
  bool checksum_rejected = false;
  try { (void)atl::apk::inspect_apk(checksum_bad_path); } catch (const atl::apk::ApkError&) { checksum_rejected = true; }
  std::filesystem::remove(checksum_bad_path);
  require(checksum_rejected, "reject a DEX with a bad Adler-32 checksum");

  const auto duplicate_zip = make_zip({
    {"AndroidManifest.xml", manifest, true},
    {"classes.dex", dex, false},
    {"classes.dex", dex, false}
  });
  const auto duplicate_path = write_fixture(duplicate_zip, "apk-runner-inspector-duplicate.apk");
  bool duplicate_rejected = false;
  try { (void)atl::apk::inspect_apk(duplicate_path); } catch (const atl::apk::ApkError&) { duplicate_rejected = true; }
  std::filesystem::remove(duplicate_path);
  require(duplicate_rejected, "reject duplicate ZIP entry names");

  const auto bad_path = write_fixture({1, 2, 3, 4, 5}, "apk-runner-inspector-invalid.apk");
  bool rejected = false;
  try { (void)atl::apk::inspect_apk(bad_path); } catch (const atl::apk::ApkError&) { rejected = true; }
  std::filesystem::remove(bad_path);
  require(rejected, "reject malformed APK instead of crashing");

  std::puts("PASS: APK ZIP validation, deflate, binary manifest, launcher, SDK, DEX magic, native ABIs, permissions");
  return 0;
}
