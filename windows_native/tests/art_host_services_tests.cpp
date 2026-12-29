#include "atl/art_host_services.h"
#include "atl/binder.h"
#include "atl/audio_service.h"

#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <fstream>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {
void require(bool condition, const char* message) {
  if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
}

void put16(std::vector<std::uint8_t>& output, std::uint16_t value) {
  output.push_back(static_cast<std::uint8_t>(value));
  output.push_back(static_cast<std::uint8_t>(value >> 8));
}
void put32(std::vector<std::uint8_t>& output, std::uint32_t value) {
  for (int i = 0; i < 4; ++i) output.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
}
std::filesystem::path write_asset_apk(const std::filesystem::path& path) {
  const std::string name = "assets/test.txt";
  const std::vector<std::uint8_t> data{'a', 's', 's', 'e', 't'};
  const auto crc = static_cast<std::uint32_t>(crc32(0, data.data(), static_cast<uInt>(data.size())));
  std::vector<std::uint8_t> zip;
  put32(zip, 0x04034b50); put16(zip, 20); put16(zip, 0); put16(zip, 0);
  put16(zip, 0); put16(zip, 0); put32(zip, crc);
  put32(zip, static_cast<std::uint32_t>(data.size())); put32(zip, static_cast<std::uint32_t>(data.size()));
  put16(zip, static_cast<std::uint16_t>(name.size())); put16(zip, 0);
  zip.insert(zip.end(), name.begin(), name.end()); zip.insert(zip.end(), data.begin(), data.end());
  const auto central_offset = static_cast<std::uint32_t>(zip.size());
  put32(zip, 0x02014b50); put16(zip, 20); put16(zip, 20); put16(zip, 0); put16(zip, 0);
  put16(zip, 0); put16(zip, 0); put32(zip, crc);
  put32(zip, static_cast<std::uint32_t>(data.size())); put32(zip, static_cast<std::uint32_t>(data.size()));
  put16(zip, static_cast<std::uint16_t>(name.size())); put16(zip, 0); put16(zip, 0);
  put16(zip, 0); put16(zip, 0); put32(zip, 0); put32(zip, 0);
  zip.insert(zip.end(), name.begin(), name.end());
  const auto central_size = static_cast<std::uint32_t>(zip.size()) - central_offset;
  put32(zip, 0x06054b50); put16(zip, 0); put16(zip, 0); put16(zip, 1); put16(zip, 1);
  put32(zip, central_size); put32(zip, central_offset); put16(zip, 0);
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.write(reinterpret_cast<const char*>(zip.data()), static_cast<std::streamsize>(zip.size()));
  require(static_cast<bool>(output), "write test APK containing an asset");
  return path;
}

int main() {
  const auto root = std::filesystem::temp_directory_path() / "atl-art-host-services-test";
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
  atl::android::AppSandbox sandbox(root, "com.example.host");
  sandbox.write_file("files/hello.txt", {'h', 'i'});
  atl::android::PermissionService permissions;
  permissions.register_manifest_permissions("com.example.host", {"android.permission.CAMERA", "android.permission.INTERNET", "android.permission.RECORD_AUDIO"});
  (void)permissions.grant("com.example.host", "android.permission.CAMERA");
  (void)permissions.grant("com.example.host", "android.permission.RECORD_AUDIO");
  atl::input::EventQueue input_events;
  atl::android::NetworkService network;
  const auto apk_path = write_asset_apk(root / "fixture.apk");
  atl::android::ApkAssetService assets(apk_path, "com.example.host");
  atl::binder::ServiceManager binder_services;
  binder_services.add_service("echo", std::make_shared<atl::binder::EchoService>());
  atl::android::AudioOutputQueue audio_output;
  atl::android::AudioInputQueue audio_input;
  AtlArtGraphicsApiV1 graphics_api{};
  graphics_api.struct_size = sizeof(graphics_api);
  graphics_api.abi_version = ATL_ART_BRIDGE_ABI_VERSION;
  graphics_api.backend = ATL_ART_GRAPHICS_NONE;
  atl::runtime::ArtHostServices host("com.example.host", sandbox, permissions, input_events,
                                     network, assets, &binder_services, &audio_output, &audio_input,
                                     &graphics_api);
  const AtlArtHostApiV1* api = host.api();

  require(api != nullptr && api->struct_size == sizeof(AtlArtHostApiV1), "host API struct and size");
  require(api->abi_version == ATL_ART_BRIDGE_ABI_VERSION, "host API version");
  require(api->graphics == &graphics_api && api->graphics->struct_size == sizeof(graphics_api),
          "optional graphics dispatch table is attached to ART host API");
  require(api->tcp_connect != nullptr && api->tcp_send != nullptr && api->tcp_receive != nullptr && api->tcp_close != nullptr,
          "TCP callbacks installed in host API");
  require(api->read_asset != nullptr, "APK asset callback installed in host API");
  require(api->elapsed_realtime_nanos(api->context) > 0, "host monotonic clock callback");
  require(api->wall_time_millis(api->context) > 0, "host wall-clock callback");
  require(api->notify_lifecycle(api->context, "com.example.host", ATL_ART_LIFECYCLE_CREATE) == ATL_ART_HOST_OK &&
          api->notify_lifecycle(api->context, "com.example.host", ATL_ART_LIFECYCLE_RESUME) == ATL_ART_HOST_OK &&
          api->notify_lifecycle(api->context, "com.example.host", ATL_ART_LIFECYCLE_PAUSE) == ATL_ART_HOST_OK &&
          api->notify_lifecycle(api->context, "com.example.host", ATL_ART_LIFECYCLE_STOP) == ATL_ART_HOST_OK,
          "ART host receives ordered application lifecycle callbacks");
  require(api->notify_lifecycle(api->context, "com.example.host", ATL_ART_LIFECYCLE_RESUME) == ATL_ART_HOST_IO_ERROR,
          "invalid lifecycle transition rejected through host API");
  require(api->permission_granted(api->context, "com.example.host", "android.permission.CAMERA") == 1,
          "declared and granted permission callback");
  require(api->permission_granted(api->context, "com.example.host", "android.permission.ACCESS_FINE_LOCATION") == 0,
          "undeclared permission callback denied");

  std::uint8_t data[8]{};
  std::uint64_t bytes_read = 0;
  require(api->read_private_file(api->context, "com.example.host", "files/hello.txt",
      data, sizeof(data), &bytes_read) == ATL_ART_HOST_OK, "host private file callback");
  require(bytes_read == 2 && data[0] == 'h' && data[1] == 'i', "private file callback copies exact bytes");
  require(api->read_private_file(api->context, "com.example.host", "files/hello.txt",
      data, 1, &bytes_read) == ATL_ART_HOST_BUFFER_TOO_SMALL && bytes_read == 2,
      "private file callback reports required buffer size");
  require(api->read_private_file(api->context, "com.other.app", "files/hello.txt",
      data, sizeof(data), &bytes_read) == ATL_ART_HOST_INVALID_ARGUMENT,
      "private file callback prevents cross-package access");
  const std::uint8_t new_data[] = {'o', 'k'};
  require(api->write_private_file(api->context, "com.example.host", "files/written.txt",
      new_data, sizeof(new_data)) == ATL_ART_HOST_OK, "host private file write callback");
  require(api->write_private_file(api->context, "com.example.host", "files/oversized.bin",
      nullptr, 64ULL * 1024ULL * 1024ULL + 1ULL) == ATL_ART_HOST_INVALID_ARGUMENT,
      "host private file callback rejects oversized buffers before allocation");
  require(sandbox.read_file("files/written.txt") == std::vector<std::uint8_t>({'o', 'k'}),
      "write callback persists exact bytes");
  require(api->remove_private_file(api->context, "com.example.host", "files/written.txt") == ATL_ART_HOST_OK,
      "host private file remove callback");
  std::uint8_t asset_buffer[16]{};
  require(api->read_asset(api->context, "com.example.host", "test.txt", asset_buffer,
      sizeof(asset_buffer), &bytes_read) == ATL_ART_HOST_OK && bytes_read == 5 &&
      std::memcmp(asset_buffer, "asset", 5) == 0, "ART bridge reads APK assets through host callback");
  require(api->read_asset(api->context, "com.example.host", "../escape", asset_buffer,
      sizeof(asset_buffer), &bytes_read) == ATL_ART_HOST_INVALID_ARGUMENT,
      "ART bridge rejects asset path traversal");
  require(api->read_asset(api->context, "com.example.host", "test.txt", asset_buffer,
      2, &bytes_read) == ATL_ART_HOST_BUFFER_TOO_SMALL && bytes_read == 5,
      "ART bridge reports required asset buffer size");

  require(api->binder_transact != nullptr && api->queue_audio != nullptr,
      "Binder and AudioTrack-style callbacks installed in host API");
  atl::binder::Parcel binder_request; binder_request.write_string("host transaction");
  std::uint8_t binder_reply_bytes[128]{}; std::uint64_t binder_reply_size=0;
  require(api->binder_transact(api->context, "com.example.host", "echo", 1,
      binder_request.bytes().data(), binder_request.bytes().size(), binder_reply_bytes,
      sizeof(binder_reply_bytes), &binder_reply_size) == ATL_ART_HOST_OK,
      "ART host Binder transaction callback");
  auto binder_reply = atl::binder::Parcel::from_bytes(
      std::span<const std::uint8_t>(binder_reply_bytes, static_cast<std::size_t>(binder_reply_size)));
  require(binder_reply.read_i32()==0 && binder_reply.read_string()=="host transaction" &&
      binder_reply.read_u64()==0, "Binder callback reply content");
  std::int16_t pcm[] = {100, -100, 200, -200};
  require(api->queue_audio(api->context, "com.example.host", 48000, 2, pcm, 4) == ATL_ART_HOST_OK,
      "ART host audio submission callback");
  atl::android::PcmBlock audio_block;
  require(audio_output.try_pop(audio_block) && audio_block.sample_rate==48000 &&
      audio_block.channels==2 && audio_block.samples.size()==4,
      "audio queue receives PCM data for the Windows output pump");
  require(api->read_audio_input != nullptr, "AudioRecord-style input callback installed");
  const float input_samples[] = {0.1F, -0.1F, 0.2F, -0.2F};
  require(audio_input.push(44100, 1, input_samples, 4), "queue captured WASAPI sample block");
  float captured[4]{}; std::uint64_t captured_count=0; std::uint32_t captured_rate=0; std::uint16_t captured_channels=0;
  require(api->read_audio_input(api->context, "com.example.host", captured, 2,
      &captured_count, &captured_rate, &captured_channels) == ATL_ART_HOST_BUFFER_TOO_SMALL &&
      captured_count==4, "AudioRecord callback reports buffer size without consuming data");
  require(api->read_audio_input(api->context, "com.example.host", captured, 4,
      &captured_count, &captured_rate, &captured_channels) == ATL_ART_HOST_OK &&
      captured_count==4 && captured_rate==44100 && captured_channels==1 && captured[2]==0.2F,
      "AudioRecord callback returns captured PCM float samples");
  require(api->binder_transact(api->context, "other.package", "echo", 1,
      binder_request.bytes().data(), binder_request.bytes().size(), binder_reply_bytes,
      sizeof(binder_reply_bytes), &binder_reply_size) == ATL_ART_HOST_PERMISSION_DENIED,
      "Binder callback rejects cross-package access");

  std::uint32_t action = 99, source = 99, pointer = 99, meta = 99;
  std::int32_t key = -1;
  float x = -1, y = -1;
  require(api->poll_input(api->context, &action, &source, &key, &pointer, &x, &y, &meta) == 0,
          "empty event queue callback");
  const auto event = atl::input::translate_pointer(atl::input::Action::down,
      atl::input::Source::touch, 12.0F, 34.0F, 5);
  require(input_events.push(event), "push test touch event");
  require(api->poll_input(api->context, &action, &source, &key, &pointer, &x, &y, &meta) == 1,
          "event callback returns queued event");
  require(action == ATL_ART_INPUT_DOWN && source == ATL_ART_INPUT_TOUCH && pointer == 5 && x == 12 && y == 34,
          "touch event maps into bridge ABI");

  std::filesystem::remove_all(root, ec);
  std::puts("PASS: ART host callbacks for clocks, lifecycle, permissions, storage, assets, Binder, audio, networking and input");
  return 0;
}
