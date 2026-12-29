#include "atl/apk_inspector.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <iomanip>
#include <cstring>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

namespace atl::apk {
namespace {

constexpr std::uint32_t kEocdSignature = 0x06054b50;
constexpr std::uint32_t kCentralSignature = 0x02014b50;
constexpr std::uint32_t kLocalSignature = 0x04034b50;
constexpr std::uint32_t kMaxEntryBytes = 512U * 1024U * 1024U;
constexpr std::uint32_t kMaxManifestBytes = 16U * 1024U * 1024U;
constexpr std::size_t kMaxZipComment = 65535;
constexpr std::string_view kAndroidNamespace = "http://schemas.android.com/apk/res/android";
constexpr std::string_view kMainAction = "android.intent.action.MAIN";
constexpr std::string_view kLauncherCategory = "android.intent.category.LAUNCHER";
constexpr std::string_view kLeanbackLauncherCategory = "android.intent.category.LEANBACK_LAUNCHER";

std::uint16_t u16(const std::vector<std::uint8_t>& b, std::size_t p) {
  if (p > b.size() || b.size() - p < 2) throw ApkError("truncated ZIP or Android binary XML (u16)");
  return static_cast<std::uint16_t>(b[p] | (static_cast<std::uint16_t>(b[p + 1]) << 8));
}

std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t p) {
  if (p > b.size() || b.size() - p < 4) throw ApkError("truncated ZIP or Android binary XML (u32)");
  return static_cast<std::uint32_t>(b[p]) |
         (static_cast<std::uint32_t>(b[p + 1]) << 8) |
         (static_cast<std::uint32_t>(b[p + 2]) << 16) |
         (static_cast<std::uint32_t>(b[p + 3]) << 24);
}

bool range_ok(std::size_t total, std::uint64_t start, std::uint64_t length) {
  return start <= total && length <= static_cast<std::uint64_t>(total) - start;
}

std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  if (!input) throw ApkError("cannot open APK: " + path.string());
  const auto end = input.tellg();
  if (end < 0) throw ApkError("cannot determine APK size");
  const auto size = static_cast<std::uint64_t>(end);
  if (size < 22) throw ApkError("file is too small to be a ZIP/APK");
  if (size > std::numeric_limits<std::size_t>::max() ||
      size > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max())) {
    throw ApkError("APK is too large for this process or standard file stream");
  }
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  input.seekg(0, std::ios::beg);
  if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
    throw ApkError("failed while reading APK");
  }
  return bytes;
}

struct ZipEntry {
  std::string name;
  std::uint16_t version_needed = 0;
  std::uint16_t flags = 0;
  std::uint16_t method = 0;
  std::uint32_t crc = 0;
  std::uint32_t compressed_size = 0;
  std::uint32_t uncompressed_size = 0;
  std::uint32_t local_offset = 0;
};

class ZipArchive final {
 public:
  explicit ZipArchive(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) { parse_directory(); }

  [[nodiscard]] const std::vector<ZipEntry>& entries() const noexcept { return entries_; }

  [[nodiscard]] std::vector<std::uint8_t> read(const ZipEntry& entry, std::uint32_t limit) const {
    if (entry.uncompressed_size > limit || entry.uncompressed_size > kMaxEntryBytes) {
      throw ApkError("APK entry exceeds configured decompression limit: " + entry.name);
    }
    if ((entry.flags & 0x0001U) != 0) throw ApkError("encrypted APK entries are unsupported: " + entry.name);
    if (entry.method != 0 && entry.method != 8) throw ApkError("unsupported ZIP compression method in " + entry.name);
    const std::size_t local = entry.local_offset;
    if (!range_ok(central_directory_offset_, local, 30) || u32(bytes_, local) != kLocalSignature) {
      throw ApkError("invalid local ZIP header or local header overlaps central directory: " + entry.name);
    }
    const auto local_version_needed = u16(bytes_, local + 4);
    const auto local_flags = u16(bytes_, local + 6);
    const auto local_method = u16(bytes_, local + 8);
    const auto local_crc = u32(bytes_, local + 14);
    const auto local_compressed_size = u32(bytes_, local + 18);
    const auto local_uncompressed_size = u32(bytes_, local + 22);
    const auto name_len = u16(bytes_, local + 26);
    const auto extra_len = u16(bytes_, local + 28);
    if (local_version_needed >= 45 || local_version_needed != entry.version_needed ||
        local_flags != entry.flags || local_method != entry.method) {
      throw ApkError("local and central ZIP version, flags or methods disagree: " + entry.name);
    }
    if (!range_ok(central_directory_offset_, static_cast<std::uint64_t>(local) + 30U,
                  static_cast<std::uint64_t>(name_len) + extra_len)) {
      throw ApkError("truncated local ZIP filename or extra field: " + entry.name);
    }
    const std::string local_name(reinterpret_cast<const char*>(bytes_.data() + local + 30), name_len);
    if (local_name != entry.name) throw ApkError("local and central ZIP filenames disagree: " + entry.name);
    const std::uint64_t data_offset = static_cast<std::uint64_t>(local) + 30U + name_len + extra_len;
    const std::uint64_t data_end = data_offset + entry.compressed_size;
    if (!range_ok(central_directory_offset_, data_offset, entry.compressed_size)) {
      throw ApkError("truncated ZIP data or data overlaps central directory: " + entry.name);
    }
    const bool has_data_descriptor = (entry.flags & 0x0008U) != 0;
    if (!has_data_descriptor) {
      if (local_crc != entry.crc || local_compressed_size != entry.compressed_size ||
          local_uncompressed_size != entry.uncompressed_size) {
        throw ApkError("local and central ZIP sizes or CRC disagree: " + entry.name);
      }
    } else if ((local_crc != 0 && local_crc != entry.crc) ||
               (local_compressed_size != 0 && local_compressed_size != entry.compressed_size) ||
               (local_uncompressed_size != 0 && local_uncompressed_size != entry.uncompressed_size)) {
      throw ApkError("local ZIP descriptor placeholders disagree with central directory: " + entry.name);
    }
    if (has_data_descriptor) {
      std::uint64_t descriptor = data_end;
      if (!range_ok(central_directory_offset_, descriptor, 4)) throw ApkError("truncated ZIP data descriptor: " + entry.name);
      if (u32(bytes_, static_cast<std::size_t>(descriptor)) == 0x08074b50U) descriptor += 4;
      if (!range_ok(central_directory_offset_, descriptor, 12) ||
          u32(bytes_, static_cast<std::size_t>(descriptor)) != entry.crc ||
          u32(bytes_, static_cast<std::size_t>(descriptor + 4)) != entry.compressed_size ||
          u32(bytes_, static_cast<std::size_t>(descriptor + 8)) != entry.uncompressed_size) {
        throw ApkError("ZIP data descriptor CRC or sizes disagree: " + entry.name);
      }
    }

    std::vector<std::uint8_t> output(entry.uncompressed_size);
    const auto* input_data = bytes_.data() + static_cast<std::size_t>(data_offset);
    if (entry.method == 0) {
      if (entry.compressed_size != entry.uncompressed_size) throw ApkError("invalid stored ZIP entry sizes: " + entry.name);
      if (!output.empty()) std::memcpy(output.data(), input_data, output.size());
    } else {
      z_stream stream{};
      stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(input_data));
      stream.avail_in = entry.compressed_size;
      Bytef empty_output = 0;
      stream.next_out = output.empty() ? &empty_output : reinterpret_cast<Bytef*>(output.data());
      stream.avail_out = output.empty() ? 1U : entry.uncompressed_size;
      if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) throw ApkError("zlib could not initialize deflate decoder");
      const int result = inflate(&stream, Z_FINISH);
      const bool valid = result == Z_STREAM_END && stream.total_out == entry.uncompressed_size &&
                         stream.total_in == entry.compressed_size;
      inflateEnd(&stream);
      if (!valid) throw ApkError("invalid deflate stream or size mismatch: " + entry.name);
    }
    const auto actual_crc = static_cast<std::uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(output.data()),
                                                             static_cast<uInt>(output.size())));
    if (actual_crc != entry.crc) throw ApkError("CRC mismatch in APK entry: " + entry.name);
    return output;
  }

  [[nodiscard]] const ZipEntry* find(std::string_view name) const noexcept {
    const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const ZipEntry& e) { return e.name == name; });
    return it == entries_.end() ? nullptr : &*it;
  }

 private:
  void parse_directory() {
    if (bytes_.size() < 22) throw ApkError("truncated ZIP end record");
    const std::size_t minimum = bytes_.size() > (22 + kMaxZipComment) ? bytes_.size() - (22 + kMaxZipComment) : 0;
    std::size_t eocd = bytes_.size();
    for (std::size_t p = bytes_.size() - 22;; --p) {
      if (u32(bytes_, p) == kEocdSignature) {
        const auto comment = u16(bytes_, p + 20);
        if (range_ok(bytes_.size(), p, 22U + comment) && p + 22U + comment == bytes_.size()) {
          eocd = p;
          break;
        }
      }
      if (p == minimum) break;
    }
    if (eocd == bytes_.size()) throw ApkError("ZIP end-of-central-directory record not found");
    if (u16(bytes_, eocd + 4) != 0 || u16(bytes_, eocd + 6) != 0 ||
        u16(bytes_, eocd + 8) != u16(bytes_, eocd + 10)) {
      throw ApkError("multi-disk ZIP/APK files are unsupported");
    }
    const auto count = u16(bytes_, eocd + 10);
    const auto directory_size = u32(bytes_, eocd + 12);
    const auto directory_offset = u32(bytes_, eocd + 16);
    if (count == 0xFFFFU || directory_size == 0xFFFFFFFFU || directory_offset == 0xFFFFFFFFU) {
      throw ApkError("ZIP64 APKs are not supported by this reader yet");
    }
    if (!range_ok(eocd, directory_offset, directory_size)) {
      throw ApkError("central directory is outside APK bounds or overlaps end record");
    }
    central_directory_offset_ = directory_offset;
    central_directory_end_ = static_cast<std::size_t>(directory_offset) + directory_size;

    std::size_t p = directory_offset;
    const std::size_t end = p + directory_size;
    entries_.reserve(count);
    std::set<std::string> unique_names;
    for (std::uint32_t i = 0; i < count; ++i) {
      if (!range_ok(end, p, 46) || u32(bytes_, p) != kCentralSignature) throw ApkError("invalid ZIP central directory entry");
      const auto name_len = u16(bytes_, p + 28);
      const auto extra_len = u16(bytes_, p + 30);
      const auto comment_len = u16(bytes_, p + 32);
      const std::uint64_t record_size = 46ULL + name_len + extra_len + comment_len;
      if (!range_ok(end, p, record_size)) throw ApkError("truncated ZIP central directory entry");
      ZipEntry entry;
      entry.version_needed = u16(bytes_, p + 6);
      entry.flags = u16(bytes_, p + 8);
      entry.method = u16(bytes_, p + 10);
      if (entry.version_needed >= 45) throw ApkError("ZIP64 or newer ZIP extensions are unsupported");
      const auto disk_start = u16(bytes_, p + 34);
      if (disk_start != 0) throw ApkError("multi-disk ZIP entries are unsupported");
      if ((entry.flags & static_cast<std::uint16_t>(~0x080EU)) != 0 ||
          (entry.method == 0 && (entry.flags & 0x0006U) != 0)) {
        throw ApkError("unsupported ZIP general-purpose flags in " + std::string(reinterpret_cast<const char*>(bytes_.data() + p + 46), name_len));
      }
      entry.crc = u32(bytes_, p + 16);
      entry.compressed_size = u32(bytes_, p + 20);
      entry.uncompressed_size = u32(bytes_, p + 24);
      entry.local_offset = u32(bytes_, p + 42);
      if (entry.compressed_size == 0xFFFFFFFFU || entry.uncompressed_size == 0xFFFFFFFFU ||
          entry.local_offset == 0xFFFFFFFFU) throw ApkError("ZIP64 entry is unsupported");
      entry.name.assign(reinterpret_cast<const char*>(bytes_.data() + p + 46), name_len);
      if (entry.name.find('\0') != std::string::npos) throw ApkError("invalid NUL byte in ZIP entry name");
      if (!unique_names.insert(entry.name).second) throw ApkError("duplicate ZIP entry name: " + entry.name);
      entries_.push_back(std::move(entry));
      p += static_cast<std::size_t>(record_size);
    }
    if (p != end) throw ApkError("ZIP central directory size does not match entry records");
    if (central_directory_end_ > eocd) throw ApkError("central directory extends into ZIP end record");
  }

  std::vector<std::uint8_t> bytes_;
  std::vector<ZipEntry> entries_;
  std::size_t central_directory_offset_ = 0;
  std::size_t central_directory_end_ = 0;
};

std::string utf16_to_utf8(const std::uint8_t* data, std::size_t units) {
  std::string out;
  for (std::size_t i = 0; i < units; ++i) {
    std::uint32_t cp = static_cast<std::uint32_t>(data[2 * i]) | (static_cast<std::uint32_t>(data[2 * i + 1]) << 8);
    if (cp >= 0xD800 && cp <= 0xDBFF) {
      if (i + 1 >= units) throw ApkError("unpaired high surrogate in Android UTF-16 string pool");
      const std::uint32_t low = static_cast<std::uint32_t>(data[2 * (i + 1)]) |
                                (static_cast<std::uint32_t>(data[2 * (i + 1) + 1]) << 8);
      if (low < 0xDC00 || low > 0xDFFF) throw ApkError("invalid UTF-16 surrogate pair in Android string pool");
      cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
      ++i;
    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
      throw ApkError("unpaired low surrogate in Android UTF-16 string pool");
    }
    if (cp <= 0x7F) out.push_back(static_cast<char>(cp));
    else if (cp <= 0x7FF) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
      out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }
  return out;
}

std::uint32_t read_len8(const std::vector<std::uint8_t>& data, std::size_t& p) {
  if (p >= data.size()) throw ApkError("truncated Android UTF-8 string length");
  std::uint32_t value = data[p++];
  if ((value & 0x80U) != 0) {
    if (p >= data.size()) throw ApkError("truncated Android UTF-8 extended length");
    value = ((value & 0x7FU) << 8) | data[p++];
  }
  return value;
}

std::uint32_t read_len16(const std::vector<std::uint8_t>& data, std::size_t& p) {
  std::uint32_t value = u16(data, p);
  p += 2;
  if ((value & 0x8000U) != 0) {
    value = ((value & 0x7FFFU) << 16) | u16(data, p);
    p += 2;
  }
  return value;
}

std::vector<std::string> parse_string_pool(const std::vector<std::uint8_t>& data, std::size_t chunk) {
  const auto header = u16(data, chunk + 2);
  const auto size = u32(data, chunk + 4);
  if (header < 28 || !range_ok(data.size(), chunk, size)) throw ApkError("invalid Android string-pool chunk");
  const auto count = u32(data, chunk + 8);
  const auto flags = u32(data, chunk + 16);
  const auto strings_start = u32(data, chunk + 20);
  if (count > 1'000'000U || strings_start >= size || !range_ok(chunk + size, chunk + header, count * 4ULL)) {
    throw ApkError("invalid Android string-pool dimensions");
  }
  const bool is_utf8 = (flags & 0x100U) != 0;
  std::vector<std::string> strings;
  strings.reserve(count);
  for (std::uint32_t i = 0; i < count; ++i) {
    const auto offset = u32(data, chunk + header + 4ULL * i);
    const std::uint64_t pos64 = static_cast<std::uint64_t>(chunk) + strings_start + offset;
    if (pos64 >= chunk + size) throw ApkError("Android string offset is out of bounds");
    std::size_t p = static_cast<std::size_t>(pos64);
    if (is_utf8) {
      const auto utf16_units = read_len8(data, p);
      const auto bytes = read_len8(data, p);
      if (!range_ok(chunk + size, p, static_cast<std::uint64_t>(bytes) + 1) || data[p + bytes] != 0) {
        throw ApkError("truncated or unterminated UTF-8 string pool item");
      }
      strings.emplace_back(reinterpret_cast<const char*>(data.data() + p), bytes);
      // UTF-8 string pools record the UTF-16 code-unit count separately.
      // Validate the byte sequence and its claimed decoded length.
      std::uint32_t actual_units = 0;
      for (std::size_t j = 0; j < bytes;) {
        const auto first = data[p + j];
        std::size_t width = 0;
        std::uint32_t code_point = 0;
        if (first <= 0x7FU) { width = 1; code_point = first; }
        else if ((first & 0xE0U) == 0xC0U) { width = 2; code_point = first & 0x1FU; }
        else if ((first & 0xF0U) == 0xE0U) { width = 3; code_point = first & 0x0FU; }
        else if ((first & 0xF8U) == 0xF0U) { width = 4; code_point = first & 0x07U; }
        else throw ApkError("invalid UTF-8 leading byte in Android string pool");
        if (j + width > bytes) throw ApkError("truncated UTF-8 code point in Android string pool");
        for (std::size_t k = 1; k < width; ++k) {
          const auto next = data[p + j + k];
          if ((next & 0xC0U) != 0x80U) throw ApkError("invalid UTF-8 continuation byte in Android string pool");
          code_point = (code_point << 6) | (next & 0x3FU);
        }
        const std::uint32_t minimum = width == 1 ? 0U : (width == 2 ? 0x80U : (width == 3 ? 0x800U : 0x10000U));
        if (code_point < minimum || code_point > 0x10FFFFU || (code_point >= 0xD800U && code_point <= 0xDFFFU)) {
          throw ApkError("non-canonical or invalid UTF-8 code point in Android string pool");
        }
        actual_units += code_point > 0xFFFFU ? 2U : 1U;
        j += width;
      }
      if (actual_units != utf16_units) throw ApkError("UTF-8/UTF-16 string length mismatch in Android string pool");
    } else {
      const auto units = read_len16(data, p);
      const std::uint64_t string_bytes = static_cast<std::uint64_t>(units) * 2;
      if (!range_ok(chunk + size, p, string_bytes + 2) || u16(data, p + static_cast<std::size_t>(string_bytes)) != 0) {
        throw ApkError("truncated or unterminated UTF-16 string pool item");
      }
      strings.push_back(utf16_to_utf8(data.data() + p, units));
    }
  }
  return strings;
}

std::string pool_string(const std::vector<std::string>& pool, std::uint32_t index) {
  if (index == 0xFFFFFFFFU) return {};
  if (index >= pool.size()) throw ApkError("Android binary XML string index out of range");
  return pool[index];
}

struct XmlAttribute { std::string namespace_uri; std::string name; std::string value; };
struct XmlEvent { bool start = false; std::string name; std::vector<XmlAttribute> attributes; };

std::vector<XmlEvent> parse_binary_xml(const std::vector<std::uint8_t>& data) {
  if (data.size() < 8 || u16(data, 0) != 0x0003U || u16(data, 2) < 8 || u32(data, 4) != data.size()) {
    throw ApkError("AndroidManifest.xml is not valid Android binary XML");
  }
  const std::size_t xml_size = u32(data, 4);
  std::vector<std::string> strings;
  std::vector<XmlEvent> events;
  std::size_t p = u16(data, 2);
  while (p < xml_size) {
    if (!range_ok(xml_size, p, 8)) throw ApkError("truncated Android XML chunk header");
    const auto type = u16(data, p);
    const auto header = u16(data, p + 2);
    const auto size = u32(data, p + 4);
    if (header < 8 || size < header || !range_ok(xml_size, p, size)) throw ApkError("invalid Android XML chunk size");
    if (type == 0x0001U) {
      strings = parse_string_pool(data, p);
    } else if (type == 0x0102U) {
      if (header < 16 || size < 36) throw ApkError("invalid Android start-element chunk");
      const auto ns = u32(data, p + 16);
      const auto name = u32(data, p + 20);
      const auto attribute_start = u16(data, p + 24);
      const auto attribute_size = u16(data, p + 26);
      const auto attribute_count = u16(data, p + 28);
      if (attribute_size < 20 || attribute_count > 4096) throw ApkError("invalid Android XML attribute table");
      const std::uint64_t attrs_pos = static_cast<std::uint64_t>(p) + 16U + attribute_start;
      if (!range_ok(p + size, attrs_pos, static_cast<std::uint64_t>(attribute_size) * attribute_count)) {
        throw ApkError("Android XML attributes exceed their chunk");
      }
      XmlEvent event;
      event.start = true;
      event.name = pool_string(strings, name);
      (void)pool_string(strings, ns);
      for (std::uint32_t i = 0; i < attribute_count; ++i) {
        const auto a = static_cast<std::size_t>(attrs_pos + static_cast<std::uint64_t>(i) * attribute_size);
        const auto attr_ns = u32(data, a);
        const auto attr_name = u32(data, a + 4);
        const auto raw_value = u32(data, a + 8);
        const auto value_type = data[a + 15];
        const auto value_data = u32(data, a + 16);
        const auto ns_name = pool_string(strings, attr_ns);
        std::string value;
        if (raw_value != 0xFFFFFFFFU) value = pool_string(strings, raw_value);
        else if (value_type == 0x03U) value = pool_string(strings, value_data);
        else if (value_type == 0x01U) value = "@0x" + [&] { std::ostringstream out; out << std::hex << value_data; return out.str(); }();
        else if (value_type == 0x02U) value = "?0x" + [&] { std::ostringstream out; out << std::hex << value_data; return out.str(); }();
        else if (value_type == 0x12U) value = value_data == 0 ? "false" : "true";
        else if (value_type == 0x11U) { std::ostringstream out; out << "0x" << std::hex << value_data; value = out.str(); }
        else if (value_type >= 0x10U && value_type <= 0x1FU) value = std::to_string(value_data);
        event.attributes.push_back({ns_name, pool_string(strings, attr_name), std::move(value)});
      }
      events.push_back(std::move(event));
    } else if (type == 0x0103U) {
      if (header < 16 || size < 24) throw ApkError("invalid Android end-element chunk");
      XmlEvent event;
      event.start = false;
      event.name = pool_string(strings, u32(data, p + 20));
      events.push_back(std::move(event));
    }
    p += size;
  }
  return events;
}

std::optional<std::string> attr(const XmlEvent& event, std::string_view name, bool android_namespace = false) {
  const std::string_view expected_namespace = android_namespace ? kAndroidNamespace : std::string_view{};
  for (const auto& item : event.attributes) {
    if (item.name == name && item.namespace_uri == expected_namespace) return item.value;
  }
  return std::nullopt;
}

std::optional<std::uint32_t> parse_u32(const std::optional<std::string>& value) {
  if (!value || value->empty()) return std::nullopt;
  try {
    std::size_t used = 0;
    const auto result = std::stoul(*value, &used, 0);
    if (used != value->size() || result > std::numeric_limits<std::uint32_t>::max()) return std::nullopt;
    return static_cast<std::uint32_t>(result);
  } catch (...) { return std::nullopt; }
}

void validate_dex_header(const std::vector<std::uint8_t>& dex, const std::string& name) {
  if (dex.size() < 112) throw ApkError("truncated DEX header in " + name);
  std::size_t header_offset = 0;
  bool container_format = false;
  do {
    if (!range_ok(dex.size(), header_offset, 112) || std::memcmp(dex.data() + header_offset, "dex\n", 4) != 0 ||
        dex[header_offset + 7] != 0 || dex[header_offset + 4] < '0' || dex[header_offset + 4] > '9' ||
        dex[header_offset + 5] < '0' || dex[header_offset + 5] > '9' ||
        dex[header_offset + 6] < '0' || dex[header_offset + 6] > '9') {
      throw ApkError("invalid DEX magic/header in " + name);
    }

    const int version = (dex[header_offset + 4] - '0') * 100 +
                        (dex[header_offset + 5] - '0') * 10 + (dex[header_offset + 6] - '0');
    if (version != 35 && (version < 37 || version > 41)) {
      throw ApkError("unsupported DEX format version in " + name);
    }
    const bool is_v41 = version == 41;
    if (container_format != is_v41 && header_offset != 0) {
      throw ApkError("mixed DEX versions in one DEX 041 container: " + name);
    }
    container_format = is_v41;

    const auto file_size = u32(dex, header_offset + 32);
    const auto header_size = u32(dex, header_offset + 36);
    const auto endian_tag = u32(dex, header_offset + 40);
    const std::uint32_t expected_header_size = is_v41 ? 120U : 112U;
    if (header_size != expected_header_size || endian_tag != 0x12345678U || file_size < header_size) {
      throw ApkError("inconsistent DEX header size, file size or endianness in " + name);
    }
    if (!is_v41 && (header_offset != 0 || file_size != dex.size())) {
      throw ApkError("DEX file size does not match its APK entry in " + name);
    }
    if (is_v41) {
      if (!range_ok(dex.size(), header_offset, 120) || u32(dex, header_offset + 112) != dex.size() ||
          u32(dex, header_offset + 116) != header_offset) {
        throw ApkError("invalid DEX 041 container bounds or header offset in " + name);
      }
      if (!range_ok(dex.size(), header_offset, file_size)) {
        throw ApkError("DEX 041 logical file extends beyond its container in " + name);
      }
    }

    const auto expected_checksum = u32(dex, header_offset + 8);
    const auto actual_checksum = static_cast<std::uint32_t>(adler32(
        1, reinterpret_cast<const Bytef*>(dex.data() + header_offset + 12), file_size - 12));
    if (expected_checksum != actual_checksum) throw ApkError("DEX Adler-32 checksum mismatch in " + name);

    const auto map_offset = u32(dex, header_offset + 52);
    std::uint64_t legacy_data_end = 0;
    if (map_offset < header_offset + header_size || !range_ok(dex.size(), map_offset, 4)) {
      throw ApkError("invalid DEX map offset in " + name);
    }
    if (!is_v41) {
      const auto data_size = u32(dex, header_offset + 104);
      const auto data_offset = u32(dex, header_offset + 108);
      legacy_data_end = static_cast<std::uint64_t>(data_offset) + data_size;
      if (data_size == 0 || data_offset < header_offset + header_size ||
          !range_ok(dex.size(), data_offset, data_size) || map_offset < data_offset ||
          !range_ok(static_cast<std::size_t>(legacy_data_end), map_offset, 4)) {
        throw ApkError("invalid DEX data section bounds in " + name);
      }
    }

    const auto map_count = u32(dex, map_offset);
    const std::uint64_t map_bytes = 4ULL + static_cast<std::uint64_t>(map_count) * 12ULL;
    if (map_count == 0 || map_count > 65536U || !range_ok(dex.size(), map_offset, map_bytes) ||
        (!is_v41 && !range_ok(static_cast<std::size_t>(legacy_data_end), map_offset, map_bytes))) {
      throw ApkError("invalid DEX map list in " + name);
    }

    constexpr std::array<std::pair<std::size_t, std::size_t>, 6> tables{{
      {56, 4}, {64, 4}, {72, 12}, {80, 8}, {88, 8}, {96, 32}
    }};
    for (const auto& [header_field_offset, item_size] : tables) {
      const auto count = u32(dex, header_offset + header_field_offset);
      const auto offset = u32(dex, header_offset + header_field_offset + 4);
      if (count == 0) continue;
      if (offset < header_offset + header_size ||
          !range_ok(dex.size(), offset, static_cast<std::uint64_t>(count) * item_size)) {
        throw ApkError("DEX identifier table is outside file bounds in " + name);
      }
    }

    if (!is_v41) break;
    const std::uint64_t next_header = static_cast<std::uint64_t>(header_offset) + file_size;
    if (next_header == dex.size()) break;
    if (next_header > dex.size() || (next_header & 3U) != 0 || !range_ok(dex.size(), next_header, 120)) {
      throw ApkError("invalid next DEX 041 header boundary in " + name);
    }
    header_offset = static_cast<std::size_t>(next_header);
  } while (header_offset < dex.size());
}

std::string qualify_activity(const std::string& package, const std::string& name) {
  if (name.empty()) return {};
  if (name.front() == '.') return package + name;
  if (name.find('.') == std::string::npos) return package + "." + name;
  return name;
}

bool valid_package_name(const std::string& package) {
  if (package.empty() || package.size() > 255) return false;
  std::size_t segments = 0;
  std::size_t start = 0;
  while (start < package.size()) {
    const auto end = package.find('.', start);
    const auto stop = end == std::string::npos ? package.size() : end;
    if (stop == start) return false;
    const auto first = static_cast<unsigned char>(package[start]);
    if (!(std::isalpha(first) || first == '_')) return false;
    for (std::size_t i = start + 1; i < stop; ++i) {
      const auto ch = static_cast<unsigned char>(package[i]);
      if (!(std::isalnum(ch) || ch == '_')) return false;
    }
    ++segments;
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return segments >= 2 && package.back() != '.';
}

std::string ini_escape(const std::string& value) {
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string escaped;
  for (const unsigned char ch : value) {
    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
        (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-' || ch == '/') {
      escaped.push_back(static_cast<char>(ch));
    } else {
      escaped.push_back('%');
      escaped.push_back(hex[ch >> 4]);
      escaped.push_back(hex[ch & 0x0F]);
    }
  }
  return escaped;
}

std::atomic<std::uint64_t> g_stage_counter{0};

std::string unique_suffix() {
  const auto ticks = static_cast<std::uint64_t>(
      std::chrono::steady_clock::now().time_since_epoch().count());
  return std::to_string(ticks) + "." + std::to_string(g_stage_counter.fetch_add(1));
}

void parse_manifest(const std::vector<std::uint8_t>& manifest, ApkSummary& summary) {
  const auto events = parse_binary_xml(manifest);
  std::string current_activity;
  std::set<std::string> actions, categories;
  bool in_filter = false;
  bool saw_manifest = false;
  for (const auto& event : events) {
    if (event.start) {
      if (event.name == "manifest") {
        saw_manifest = true;
        summary.package_name = attr(event, "package").value_or("");
        summary.version_code = parse_u32(attr(event, "versionCode", true));
        summary.version_name = attr(event, "versionName", true).value_or("");
      } else if (event.name == "uses-sdk") {
        summary.min_sdk = parse_u32(attr(event, "minSdkVersion", true));
        summary.target_sdk = parse_u32(attr(event, "targetSdkVersion", true));
      } else if (event.name == "uses-permission" || event.name == "uses-permission-sdk-23" ||
                 event.name == "uses-permission-sdk-m") {
        const auto name = attr(event, "name", true);
        if (name && !name->empty()) summary.permissions.push_back(*name);
      } else if (event.name == "application") {
        summary.application_label = attr(event, "label", true).value_or("");
      } else if (event.name == "activity") {
        current_activity = qualify_activity(summary.package_name, attr(event, "name", true).value_or(""));
      } else if (event.name == "activity-alias") {
        current_activity = qualify_activity(summary.package_name, attr(event, "targetActivity", true).value_or(""));
      } else if (event.name == "intent-filter") {
        in_filter = true;
        actions.clear();
        categories.clear();
      } else if (in_filter && event.name == "action") {
        const auto name = attr(event, "name", true);
        if (name) actions.insert(*name);
      } else if (in_filter && event.name == "category") {
        const auto name = attr(event, "name", true);
        if (name) categories.insert(*name);
      }
    } else {
      if (event.name == "intent-filter") {
        if (!current_activity.empty() && actions.contains(std::string(kMainAction)) &&
            (categories.contains(std::string(kLauncherCategory)) ||
             categories.contains(std::string(kLeanbackLauncherCategory)))) {
          summary.launchable_activities.push_back(current_activity);
        }
        in_filter = false;
      } else if (event.name == "activity" || event.name == "activity-alias") {
        current_activity.clear();
      }
    }
  }
  if (!saw_manifest || summary.package_name.empty()) throw ApkError("AndroidManifest.xml has no package name");
  std::sort(summary.launchable_activities.begin(), summary.launchable_activities.end());
  summary.launchable_activities.erase(std::unique(summary.launchable_activities.begin(), summary.launchable_activities.end()),
                                      summary.launchable_activities.end());
  std::sort(summary.permissions.begin(), summary.permissions.end());
  summary.permissions.erase(std::unique(summary.permissions.begin(), summary.permissions.end()), summary.permissions.end());
}

}  // namespace

ApkSummary inspect_apk(const std::filesystem::path& path) {
  auto raw = read_file(path);
  ZipArchive archive(std::move(raw));
  ApkSummary summary;
  summary.apk_size = std::filesystem::file_size(path);
  summary.archive_entries = static_cast<std::uint32_t>(archive.entries().size());
  const ZipEntry* manifest = archive.find("AndroidManifest.xml");
  if (manifest == nullptr) throw ApkError("APK is missing AndroidManifest.xml");
  parse_manifest(archive.read(*manifest, kMaxManifestBytes), summary);

  for (const auto& entry : archive.entries()) {
    if (entry.name == "classes.dex" ||
        (entry.name.size() > 11 && entry.name.starts_with("classes") && entry.name.ends_with(".dex"))) {
      auto dex = archive.read(entry, kMaxEntryBytes);
      validate_dex_header(dex, entry.name);
      summary.dex_files.push_back(entry.name);
    }
    if (entry.name.starts_with("lib/") && entry.name.ends_with(".so")) {
      const auto slash = entry.name.find('/', 4);
      if (slash != std::string::npos && slash + 1 < entry.name.size() - 3 &&
          entry.name.find('/', slash + 1) == std::string::npos) {
        summary.native_libraries[entry.name.substr(4, slash - 4)].push_back(entry.name.substr(slash + 1));
      }
    }
  }
  std::sort(summary.dex_files.begin(), summary.dex_files.end());
  for (auto& [abi, libraries] : summary.native_libraries) {
    (void)abi;
    std::sort(libraries.begin(), libraries.end());
  }
  return summary;
}

std::vector<std::uint8_t> extract_apk_entry(const std::filesystem::path& apk_path,
                                            const std::string& entry_name,
                                            std::uint32_t max_bytes) {
  if (entry_name.empty()) throw ApkError("APK entry name must not be empty");
  auto raw = read_file(apk_path);
  ZipArchive archive(std::move(raw));
  const ZipEntry* entry = archive.find(entry_name);
  if (entry == nullptr) throw ApkError("APK entry was not found: " + entry_name);
  return archive.read(*entry, max_bytes);
}

StagedPackage stage_apk(const std::filesystem::path& source_apk,
                        const std::filesystem::path& install_root) {
  if (install_root.empty()) throw ApkError("install root must not be empty");
  ApkSummary summary = inspect_apk(source_apk);
  if (!valid_package_name(summary.package_name)) {
    throw ApkError("manifest package name is not a safe Android application identifier");
  }

  std::error_code ec;
  std::filesystem::create_directories(install_root, ec);
  if (ec) throw ApkError("cannot create APK install root: " + ec.message());
  const auto canonical_root = std::filesystem::weakly_canonical(install_root, ec);
  if (ec || !std::filesystem::is_directory(canonical_root)) {
    throw ApkError("APK install root is not a valid directory");
  }

  const auto target = canonical_root / summary.package_name;
  const auto suffix = unique_suffix();
  const auto temporary = canonical_root / ("." + summary.package_name + ".installing." + suffix);
  const auto backup = canonical_root / ("." + summary.package_name + ".backup." + suffix);
  const auto target_status = std::filesystem::symlink_status(target, ec);
  if (!ec && std::filesystem::is_symlink(target_status)) {
    throw ApkError("refusing to replace an installed-package symlink");
  }
  ec.clear();

  bool moved_old = false;
  bool committed = false;
  try {
    const bool made_temporary = std::filesystem::create_directory(temporary, ec);
    if (ec || !made_temporary) throw ApkError("could not create a unique temporary install directory");
    const auto staged_apk = temporary / "base.apk";
    std::filesystem::copy_file(source_apk, staged_apk, std::filesystem::copy_options::none);

    // Re-inspect the copied bytes. This closes the source-file TOCTOU window
    // between initial validation and the actual staged copy.
    const ApkSummary copied_summary = inspect_apk(staged_apk);
    if (copied_summary.package_name != summary.package_name ||
        copied_summary.apk_size != summary.apk_size) {
      throw ApkError("APK changed while it was being staged");
    }

    const auto data_dir = temporary / "data";
    std::filesystem::create_directory(data_dir);
    std::ofstream metadata(temporary / "package.ini", std::ios::binary | std::ios::trunc);
    if (!metadata) throw ApkError("cannot create staged package metadata");
    metadata << "format=1\n"
             << "package=" << ini_escape(summary.package_name) << "\n"
             << "apk=base.apk\n"
             << "apk_size=" << summary.apk_size << "\n"
             << "min_sdk=" << (summary.min_sdk ? std::to_string(*summary.min_sdk) : "") << "\n"
             << "target_sdk=" << (summary.target_sdk ? std::to_string(*summary.target_sdk) : "") << "\n"
             << "version_code=" << (summary.version_code ? std::to_string(*summary.version_code) : "") << "\n"
             << "version_name=" << ini_escape(summary.version_name) << "\n";
    for (const auto& activity : summary.launchable_activities) {
      metadata << "launch_activity=" << ini_escape(activity) << "\n";
    }
    for (const auto& [abi, libraries] : summary.native_libraries) {
      (void)libraries;
      metadata << "native_abi=" << ini_escape(abi) << "\n";
    }
    metadata.flush();
    if (!metadata) throw ApkError("failed writing staged package metadata");
    metadata.close();
    if (metadata.fail()) throw ApkError("failed closing staged package metadata");

    if (std::filesystem::exists(target)) {
      if (!std::filesystem::is_directory(target)) {
        throw ApkError("existing package destination is not a directory");
      }
      std::filesystem::rename(target, backup);
      moved_old = true;
    }
    std::filesystem::rename(temporary, target);
    committed = true;
    if (moved_old) {
      // The new install is already committed. Backup cleanup must not turn a
      // successful install into a reported failure; an undeletable backup is
      // harmless and can be cleaned by a later maintenance pass.
      std::error_code backup_cleanup_error;
      std::filesystem::remove_all(backup, backup_cleanup_error);
    }

    StagedPackage result;
    result.summary = std::move(summary);
    result.install_directory = target;
    result.apk_path = target / "base.apk";
    result.data_directory = target / "data";
    return result;
  } catch (const std::exception& error) {
    std::error_code cleanup_error;
    if (!committed) std::filesystem::remove_all(temporary, cleanup_error);
    if (moved_old && !std::filesystem::exists(target)) {
      cleanup_error.clear();
      std::filesystem::rename(backup, target, cleanup_error);
    }
    throw ApkError(std::string("failed to stage APK: ") + error.what());
  }
}

bool uninstall_staged_package(const std::string& package_name,
                              const std::filesystem::path& install_root) {
  if (!valid_package_name(package_name)) throw ApkError("package name is not a safe Android application identifier");
  std::error_code ec;
  const auto canonical_root = std::filesystem::weakly_canonical(install_root, ec);
  if (ec || !std::filesystem::is_directory(canonical_root)) return false;
  const auto target = canonical_root / package_name;
  const auto status = std::filesystem::symlink_status(target, ec);
  if (ec || !std::filesystem::exists(status)) return false;
  if (std::filesystem::is_symlink(status) || !std::filesystem::is_directory(status)) {
    throw ApkError("refusing to remove a package path that is not a real directory");
  }
  const auto removed = std::filesystem::remove_all(target, ec);
  if (ec) throw ApkError("could not remove staged package: " + ec.message());
  return removed != 0;
}

}  // namespace atl::apk
