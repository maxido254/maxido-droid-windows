#pragma once

#include "atl/android_services.h"
#include "atl/apk_asset_service.h"
#include "atl/art_bridge_contract.h"
#include "atl/audio_service.h"
#include "atl/binder.h"
#include "atl/input_adapter.h"
#include "atl/network_service.h"

#include <mutex>
#include <string>

namespace atl::runtime {

// Binds one running package's Windows host services to the versioned ART C
// bridge callbacks. The object must outlive the ART bridge while it is in use.
class ArtHostServices final {
 public:
  ArtHostServices(std::string package_name, android::AppSandbox& sandbox,
                  android::PermissionService& permissions, input::EventQueue& input_events,
                  android::NetworkService& network, android::ApkAssetService& assets,
                  binder::ServiceManager* binder_services = nullptr,
                  android::AudioOutputQueue* audio_output = nullptr,
                  android::AudioInputQueue* audio_input = nullptr,
                  const AtlArtGraphicsApiV1* graphics_api = nullptr);
  [[nodiscard]] const AtlArtHostApiV1* api() const noexcept { return &api_; }

 private:
  static void ATL_ART_CALL log_callback(void* context, std::int32_t level, const char* message);
  static std::uint64_t ATL_ART_CALL clock_callback(void* context);
  static std::uint64_t ATL_ART_CALL wall_clock_callback(void* context);
  static std::int32_t ATL_ART_CALL lifecycle_callback(void* context,
      const char* package_name, std::uint32_t action);
  static std::int32_t ATL_ART_CALL permission_callback(void* context,
      const char* package_name, const char* permission);
  static std::int32_t ATL_ART_CALL read_file_callback(void* context,
      const char* package_name, const char* relative_path,
      std::uint8_t* output, std::uint64_t capacity, std::uint64_t* bytes_read);
  static std::int32_t ATL_ART_CALL write_file_callback(void* context,
      const char* package_name, const char* relative_path,
      const std::uint8_t* input, std::uint64_t input_size);
  static std::int32_t ATL_ART_CALL remove_file_callback(void* context,
      const char* package_name, const char* relative_path);
  static std::int32_t ATL_ART_CALL read_asset_callback(void* context,
      const char* package_name, const char* asset_path,
      std::uint8_t* output, std::uint64_t capacity, std::uint64_t* bytes_read);
  static std::int32_t ATL_ART_CALL tcp_connect_callback(void* context,
      const char* package_name, const char* host, std::uint32_t port,
      std::uint32_t connect_timeout_ms, std::uint32_t io_timeout_ms,
      std::uint64_t* socket_id);
  static std::int32_t ATL_ART_CALL tcp_send_callback(void* context,
      const char* package_name, std::uint64_t socket_id,
      const std::uint8_t* input, std::uint64_t input_size, std::uint64_t* bytes_sent);
  static std::int32_t ATL_ART_CALL tcp_receive_callback(void* context,
      const char* package_name, std::uint64_t socket_id,
      std::uint8_t* output, std::uint64_t capacity, std::uint64_t* bytes_read);
  static std::int32_t ATL_ART_CALL tcp_close_callback(void* context,
      const char* package_name, std::uint64_t socket_id);
  static std::int32_t ATL_ART_CALL binder_callback(void* context,
      const char* package_name, const char* service_name, std::uint32_t transaction_code,
      const std::uint8_t* request, std::uint64_t request_size, std::uint8_t* reply,
      std::uint64_t reply_capacity, std::uint64_t* reply_size);
  static std::int32_t ATL_ART_CALL audio_input_callback(void* context, const char* package_name,
      float* output, std::uint64_t output_capacity_samples, std::uint64_t* samples_read,
      std::uint32_t* sample_rate, std::uint16_t* channels);
  static std::int32_t ATL_ART_CALL audio_callback(void* context, const char* package_name,
      std::uint32_t sample_rate, std::uint16_t channels, const std::int16_t* samples,
      std::uint64_t sample_count);
  static std::int32_t ATL_ART_CALL input_callback(void* context,
      std::uint32_t* action, std::uint32_t* source, std::int32_t* key_code,
      std::uint32_t* pointer_id, float* x, float* y, std::uint32_t* meta_state);

  std::string package_name_;
  android::AppSandbox& sandbox_;
  android::PermissionService& permissions_;
  input::EventQueue& input_events_;
  android::NetworkService& network_;
  android::ApkAssetService& assets_;
  binder::ServiceManager* binder_services_;
  android::AudioOutputQueue* audio_output_;
  android::AudioInputQueue* audio_input_;
  android::AppLifecycle lifecycle_;
  std::mutex lifecycle_mutex_;
  AtlArtHostApiV1 api_{};
};

}  // namespace atl::runtime
