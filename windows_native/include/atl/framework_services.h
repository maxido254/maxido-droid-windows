#pragma once

#include "atl/android_services.h"
#include "atl/apk_inspector.h"
#include "atl/audio_service.h"
#include "atl/binder.h"
#include "atl/input_adapter.h"

#include <cstdint>
#include <string>

namespace atl::android {

// Registers the host's deliberately limited, local Android-framework service
// facade with the ART bridge Binder broker. This is NOT Android's Binder wire
// protocol, ServiceManager daemon, PackageManager, ActivityManager or system_server.
// It gives a separately built ART bridge a stable host-service contract while
// the actual Android framework port is developed.
class HostFrameworkServices final {
 public:
  HostFrameworkServices(binder::ServiceManager& manager, const apk::ApkSummary& package,
                        PermissionService& permissions, input::EventQueue& input_events,
                        AudioOutputQueue& audio_output, AudioInputQueue& audio_input);
};

namespace framework_txn {
inline constexpr std::uint32_t kGetPackageInfo = 1;
inline constexpr std::uint32_t kCheckPermission = 1;
inline constexpr std::uint32_t kReadClock = 1;
inline constexpr std::uint32_t kGetConnectivity = 1;
inline constexpr std::uint32_t kPollInput = 1;
inline constexpr std::uint32_t kGetAudioQueueState = 1;
}  // namespace framework_txn

}  // namespace atl::android
