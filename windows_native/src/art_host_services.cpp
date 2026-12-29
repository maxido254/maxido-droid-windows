#include "atl/art_host_services.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <span>
#include <utility>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace atl::runtime {
namespace {
constexpr std::int32_t kHostOk = ATL_ART_HOST_OK;
constexpr std::int32_t kHostInvalidArgument = ATL_ART_HOST_INVALID_ARGUMENT;
constexpr std::int32_t kHostBufferTooSmall = ATL_ART_HOST_BUFFER_TOO_SMALL;
constexpr std::int32_t kHostIoError = ATL_ART_HOST_IO_ERROR;
constexpr std::int32_t kHostPermissionDenied = ATL_ART_HOST_PERMISSION_DENIED;
constexpr std::uint64_t kMaxBridgeNetworkBuffer = 16ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kMaxBridgePrivateFileBuffer = 64ULL * 1024ULL * 1024ULL;

std::uint32_t action_value(input::Action action) {
  return static_cast<std::uint32_t>(action);
}
std::uint32_t source_value(input::Source source) {
  return static_cast<std::uint32_t>(source);
}
}  // namespace

ArtHostServices::ArtHostServices(std::string package_name, android::AppSandbox& sandbox,
                                 android::PermissionService& permissions,
                                 input::EventQueue& input_events,
                                 android::NetworkService& network,
                                 android::ApkAssetService& assets,
                                 binder::ServiceManager* binder_services,
                                 android::AudioOutputQueue* audio_output,
                                 android::AudioInputQueue* audio_input,
                                 const AtlArtGraphicsApiV1* graphics_api)
    : package_name_(std::move(package_name)), sandbox_(sandbox),
      permissions_(permissions), input_events_(input_events), network_(network), assets_(assets),
      binder_services_(binder_services), audio_output_(audio_output), audio_input_(audio_input) {
  if (!android::AppSandbox::valid_package_name(package_name_) ||
      package_name_ != sandbox_.package_name() || package_name_ != assets_.package_name()) {
    throw android::ServiceError("ART host service package does not match its app sandbox");
  }
  api_.struct_size = sizeof(AtlArtHostApiV1);
  api_.abi_version = ATL_ART_BRIDGE_ABI_VERSION;
  if (graphics_api != nullptr && (graphics_api->abi_version != ATL_ART_BRIDGE_ABI_VERSION ||
      graphics_api->struct_size < sizeof(AtlArtGraphicsApiV1))) {
    throw android::ServiceError("graphics host API does not satisfy ABI v1");
  }
  api_.graphics = graphics_api;
  api_.context = this;
  api_.log = &ArtHostServices::log_callback;
  api_.elapsed_realtime_nanos = &ArtHostServices::clock_callback;
  api_.wall_time_millis = &ArtHostServices::wall_clock_callback;
  api_.notify_lifecycle = &ArtHostServices::lifecycle_callback;
  api_.binder_transact = binder_services_ ? &ArtHostServices::binder_callback : nullptr;
  api_.queue_audio = audio_output_ ? &ArtHostServices::audio_callback : nullptr;
  api_.read_audio_input = audio_input_ ? &ArtHostServices::audio_input_callback : nullptr;
  api_.permission_granted = &ArtHostServices::permission_callback;
  api_.read_private_file = &ArtHostServices::read_file_callback;
  api_.write_private_file = &ArtHostServices::write_file_callback;
  api_.remove_private_file = &ArtHostServices::remove_file_callback;
  api_.poll_input = &ArtHostServices::input_callback;
  api_.tcp_connect = &ArtHostServices::tcp_connect_callback;
  api_.tcp_send = &ArtHostServices::tcp_send_callback;
  api_.tcp_receive = &ArtHostServices::tcp_receive_callback;
  api_.tcp_close = &ArtHostServices::tcp_close_callback;
  api_.read_asset = &ArtHostServices::read_asset_callback;
}

void ATL_ART_CALL ArtHostServices::log_callback(void*, std::int32_t level, const char* message) {
  if (message == nullptr) return;
#ifdef _WIN32
  const std::string line = "[APK Runner ART " + std::to_string(level) + "] " + message + "\r\n";
  OutputDebugStringA(line.c_str());
#else
  std::fprintf(stderr, "[APK Runner ART %d] %s\n", level, message);
#endif
}

std::uint64_t ATL_ART_CALL ArtHostServices::clock_callback(void*) {
  return android::SystemClock::elapsed_realtime_nanos();
}

std::uint64_t ATL_ART_CALL ArtHostServices::wall_clock_callback(void*) {
  return android::SystemClock::wall_time_millis();
}

std::int32_t ATL_ART_CALL ArtHostServices::lifecycle_callback(void* context,
    const char* package_name, std::uint32_t action) {
  if (context == nullptr || package_name == nullptr) return kHostInvalidArgument;
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.package_name_ != package_name) return kHostInvalidArgument;
  try {
    std::lock_guard lock(self.lifecycle_mutex_);
    switch (action) {
      case ATL_ART_LIFECYCLE_CREATE: self.lifecycle_.start(); break;
      case ATL_ART_LIFECYCLE_RESUME: self.lifecycle_.resume(); break;
      case ATL_ART_LIFECYCLE_PAUSE: self.lifecycle_.pause(); break;
      case ATL_ART_LIFECYCLE_STOP: self.lifecycle_.stop(); break;
      default: return kHostInvalidArgument;
    }
    return kHostOk;
  } catch (...) {
    return kHostIoError;
  }
}

std::int32_t ATL_ART_CALL ArtHostServices::permission_callback(void* context,
    const char* package_name, const char* permission) {
  if (context == nullptr || package_name == nullptr || permission == nullptr) return 0;
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.package_name_ != package_name) return 0;
  return self.permissions_.is_granted(package_name, permission) ? 1 : 0;
}

std::int32_t ATL_ART_CALL ArtHostServices::read_file_callback(void* context,
    const char* package_name, const char* relative_path,
    std::uint8_t* output, std::uint64_t capacity, std::uint64_t* bytes_read) {
  if (bytes_read != nullptr) *bytes_read = 0;
  if (context == nullptr || package_name == nullptr || relative_path == nullptr || bytes_read == nullptr) {
    return kHostInvalidArgument;
  }
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.package_name_ != package_name) return kHostInvalidArgument;
  try {
    const auto contents = self.sandbox_.read_file(relative_path);
    *bytes_read = contents.size();
    if (contents.size() > capacity || (contents.size() != 0 && output == nullptr)) {
      return kHostBufferTooSmall;
    }
    if (!contents.empty()) std::memcpy(output, contents.data(), contents.size());
    return kHostOk;
  } catch (...) {
    return kHostIoError;
  }
}


std::int32_t ATL_ART_CALL ArtHostServices::write_file_callback(void* context,
    const char* package_name, const char* relative_path,
    const std::uint8_t* input, std::uint64_t input_size) {
  if (context == nullptr || package_name == nullptr || relative_path == nullptr ||
      (input_size != 0 && input == nullptr) || input_size > kMaxBridgePrivateFileBuffer ||
      input_size > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
    return kHostInvalidArgument;
  }
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.package_name_ != package_name) return kHostInvalidArgument;
  try {
    std::vector<std::uint8_t> contents;
    if (input_size != 0) contents.assign(input, input + static_cast<std::size_t>(input_size));
    self.sandbox_.write_file(relative_path, contents);
    return kHostOk;
  } catch (...) {
    return kHostIoError;
  }
}

std::int32_t ATL_ART_CALL ArtHostServices::remove_file_callback(void* context,
    const char* package_name, const char* relative_path) {
  if (context == nullptr || package_name == nullptr || relative_path == nullptr) return kHostInvalidArgument;
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.package_name_ != package_name) return kHostInvalidArgument;
  try {
    return self.sandbox_.remove_file(relative_path) ? kHostOk : kHostIoError;
  } catch (...) {
    return kHostIoError;
  }
}



std::int32_t ATL_ART_CALL ArtHostServices::read_asset_callback(void* context,
    const char* package_name, const char* asset_path,
    std::uint8_t* output, std::uint64_t capacity, std::uint64_t* bytes_read) {
  if (bytes_read != nullptr) *bytes_read = 0;
  if (context == nullptr || package_name == nullptr || asset_path == nullptr || bytes_read == nullptr ||
      (capacity != 0 && output == nullptr) ||
      capacity > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
    return kHostInvalidArgument;
  }
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.package_name_ != package_name || self.assets_.package_name() != package_name ||
      !android::ApkAssetService::valid_asset_path(asset_path)) {
    return kHostInvalidArgument;
  }
  try {
    const auto contents = self.assets_.read_asset(asset_path);
    *bytes_read = contents.size();
    if (contents.size() > capacity || (contents.size() != 0 && output == nullptr)) {
      return kHostBufferTooSmall;
    }
    if (!contents.empty()) std::memcpy(output, contents.data(), contents.size());
    return kHostOk;
  } catch (...) {
    return kHostIoError;
  }
}

std::int32_t ATL_ART_CALL ArtHostServices::tcp_connect_callback(void* context,
    const char* package_name, const char* host, std::uint32_t port,
    std::uint32_t connect_timeout_ms, std::uint32_t io_timeout_ms,
    std::uint64_t* socket_id) {
  if (socket_id != nullptr) *socket_id = 0;
  if (context == nullptr || package_name == nullptr || host == nullptr || socket_id == nullptr ||
      port == 0 || port > 65535 || connect_timeout_ms == 0 || io_timeout_ms == 0) {
    return kHostInvalidArgument;
  }
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.package_name_ != package_name) return kHostInvalidArgument;
  if (!self.permissions_.is_granted(package_name, "android.permission.INTERNET")) {
    return ATL_ART_HOST_PERMISSION_DENIED;
  }
  try {
    *socket_id = self.network_.connect_tcp(host, static_cast<std::uint16_t>(port),
                                            connect_timeout_ms, io_timeout_ms);
    return kHostOk;
  } catch (...) {
    return kHostIoError;
  }
}

std::int32_t ATL_ART_CALL ArtHostServices::tcp_send_callback(void* context,
    const char* package_name, std::uint64_t socket_id,
    const std::uint8_t* input, std::uint64_t input_size, std::uint64_t* bytes_sent) {
  if (bytes_sent != nullptr) *bytes_sent = 0;
  if (context == nullptr || package_name == nullptr || bytes_sent == nullptr ||
      (input_size != 0 && input == nullptr) ||
      input_size > kMaxBridgeNetworkBuffer ||
      input_size > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
    return kHostInvalidArgument;
  }
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.package_name_ != package_name) return kHostInvalidArgument;
  if (!self.permissions_.is_granted(package_name, "android.permission.INTERNET")) {
    return ATL_ART_HOST_PERMISSION_DENIED;
  }
  try {
    const auto bytes = std::span<const std::uint8_t>(input, static_cast<std::size_t>(input_size));
    *bytes_sent = self.network_.send(socket_id, bytes);
    return kHostOk;
  } catch (...) {
    return kHostIoError;
  }
}

std::int32_t ATL_ART_CALL ArtHostServices::tcp_receive_callback(void* context,
    const char* package_name, std::uint64_t socket_id,
    std::uint8_t* output, std::uint64_t capacity, std::uint64_t* bytes_read) {
  if (bytes_read != nullptr) *bytes_read = 0;
  if (context == nullptr || package_name == nullptr || bytes_read == nullptr ||
      (capacity != 0 && output == nullptr) || capacity > kMaxBridgeNetworkBuffer ||
      capacity > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
    return kHostInvalidArgument;
  }
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.package_name_ != package_name) return kHostInvalidArgument;
  if (!self.permissions_.is_granted(package_name, "android.permission.INTERNET")) {
    return ATL_ART_HOST_PERMISSION_DENIED;
  }
  try {
    const auto received = self.network_.receive(socket_id, static_cast<std::size_t>(capacity));
    *bytes_read = received.size();
    if (!received.empty()) std::memcpy(output, received.data(), received.size());
    return kHostOk;
  } catch (...) {
    return kHostIoError;
  }
}

std::int32_t ATL_ART_CALL ArtHostServices::tcp_close_callback(void* context,
    const char* package_name, std::uint64_t socket_id) {
  if (context == nullptr || package_name == nullptr || socket_id == 0) return kHostInvalidArgument;
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.package_name_ != package_name) return kHostInvalidArgument;
  // Closing a previously opened socket must remain possible after permission
  // revocation, otherwise an app could leak native sockets until process exit.
  return self.network_.close(socket_id) ? kHostOk : kHostIoError;
}

std::int32_t ATL_ART_CALL ArtHostServices::binder_callback(void* context,
    const char* package_name, const char* service_name, std::uint32_t transaction_code,
    const std::uint8_t* request, std::uint64_t request_size, std::uint8_t* reply,
    std::uint64_t reply_capacity, std::uint64_t* reply_size) {
  if (reply_size) *reply_size = 0;
  if (!context || !package_name || !service_name || !reply_size ||
      (request_size != 0 && !request) || (reply_capacity != 0 && !reply) ||
      request_size > 4ULL * 1024ULL * 1024ULL || reply_capacity > 4ULL * 1024ULL * 1024ULL) {
    return kHostInvalidArgument;
  }
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.binder_services_ == nullptr || self.package_name_ != package_name) return kHostPermissionDenied;
  try {
    const auto incoming = binder::Parcel::from_bytes(
        std::span<const std::uint8_t>(request, static_cast<std::size_t>(request_size)));
    binder::Transaction transaction;
    transaction.code = transaction_code;
    transaction.caller_id = 0; // app identity is separately bound in this host object.
    transaction.data = incoming;
    const auto outgoing = self.binder_services_->transact(service_name, transaction);
    *reply_size = outgoing.bytes().size();
    if (reply_capacity < outgoing.bytes().size()) return kHostBufferTooSmall;
    if (!outgoing.bytes().empty()) std::memcpy(reply, outgoing.bytes().data(), outgoing.bytes().size());
    return kHostOk;
  } catch (const binder::BinderError&) {
    return kHostIoError;
  } catch (...) {
    return kHostIoError;
  }
}

std::int32_t ATL_ART_CALL ArtHostServices::audio_input_callback(void* context,
    const char* package_name, float* output, std::uint64_t output_capacity_samples,
    std::uint64_t* samples_read, std::uint32_t* sample_rate, std::uint16_t* channels) {
  if (samples_read) *samples_read = 0;
  if (sample_rate) *sample_rate = 0;
  if (channels) *channels = 0;
  if (!context || !package_name || !samples_read || !sample_rate || !channels ||
      (output_capacity_samples != 0 && !output) || output_capacity_samples > 4ULL * 1024ULL * 1024ULL) {
    return kHostInvalidArgument;
  }
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.audio_input_ == nullptr || self.package_name_ != package_name) return kHostPermissionDenied;
  if (!self.permissions_.is_granted(package_name, "android.permission.RECORD_AUDIO")) return kHostPermissionDenied;
  std::size_t required = 0;
  if (!self.audio_input_->peek(*sample_rate, *channels, required)) return ATL_ART_POLL_EMPTY;
  *samples_read = required;
  if (output_capacity_samples < required) return kHostBufferTooSmall;
  android::PcmInputBlock block;
  if (!self.audio_input_->try_pop(block)) return ATL_ART_POLL_EMPTY;
  *sample_rate = block.sample_rate;
  *channels = block.channels;
  *samples_read = block.samples.size();
  std::copy(block.samples.begin(), block.samples.end(), output);
  return kHostOk;
}

std::int32_t ATL_ART_CALL ArtHostServices::audio_callback(void* context,
    const char* package_name, std::uint32_t sample_rate, std::uint16_t channels,
    const std::int16_t* samples, std::uint64_t sample_count) {
  if (!context || !package_name || (sample_count != 0 && !samples) ||
      sample_count > 2ULL * 1024ULL * 1024ULL) return kHostInvalidArgument;
  auto& self = *static_cast<ArtHostServices*>(context);
  if (self.audio_output_ == nullptr || self.package_name_ != package_name) return kHostPermissionDenied;
  try {
    self.audio_output_->submit(sample_rate, channels, samples, static_cast<std::size_t>(sample_count));
    return kHostOk;
  } catch (...) {
    return kHostIoError;
  }
}

std::int32_t ATL_ART_CALL ArtHostServices::input_callback(void* context,
    std::uint32_t* action, std::uint32_t* source, std::int32_t* key_code,
    std::uint32_t* pointer_id, float* x, float* y, std::uint32_t* meta_state) {
  if (context == nullptr || action == nullptr || source == nullptr || key_code == nullptr ||
      pointer_id == nullptr || x == nullptr || y == nullptr || meta_state == nullptr) {
    return kHostInvalidArgument;
  }
  auto& self = *static_cast<ArtHostServices*>(context);
  input::Event event;
  if (!self.input_events_.try_pop(event)) return ATL_ART_POLL_EMPTY;
  *action = action_value(event.action);
  *source = source_value(event.source);
  *key_code = event.android_keycode;
  *pointer_id = event.pointer_id;
  *x = event.x;
  *y = event.y;
  *meta_state = event.meta_state;
  return ATL_ART_POLL_EVENT;
}

}  // namespace atl::runtime
