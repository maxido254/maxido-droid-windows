#include "atl/framework_services.h"

#include <iostream>
#include <stdexcept>
#include <memory>

namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
}

int main() {
  try {
    atl::apk::ApkSummary package;
    package.package_name = "com.example.framework";
    package.application_label = "Framework Test";
    package.version_name = "2.1";
    package.version_code = 21;
    package.min_sdk = 23;
    package.target_sdk = 35;
    package.permissions = {"android.permission.INTERNET", "android.permission.CAMERA"};

    atl::android::PermissionService permissions;
    permissions.register_manifest_permissions(package.package_name, package.permissions);
    (void)permissions.grant(package.package_name, "android.permission.CAMERA");
    atl::input::EventQueue input_events;
    require(input_events.push(atl::input::translate_pointer(atl::input::Action::down,
        atl::input::Source::touch, 12.5F, 44.25F, 3)), "input setup failed");
    atl::android::AudioOutputQueue output_audio;
    atl::android::AudioInputQueue input_audio;
    const std::int16_t samples[] = {1, -1};
    output_audio.submit(48000, 1, samples, 2);

    atl::binder::ServiceManager manager;
    atl::android::HostFrameworkServices framework(manager, package, permissions,
        input_events, output_audio, input_audio);
    require(manager.list_services().size() == 6, "framework service registration count is wrong");

    atl::binder::Transaction request;
    request.code = atl::android::framework_txn::kGetPackageInfo;
    auto response = manager.transact("package", request);
    require(response.read_i32() == 0, "package service status failed");
    require(response.read_string() == package.package_name, "package name mismatch");
    require(response.read_string() == package.application_label, "application label mismatch");
    require(response.read_string() == package.version_name, "version name mismatch");
    require(response.read_u32() == 21 && response.read_u32() == 23 && response.read_u32() == 35,
            "package version/SDK data mismatch");
    require(response.read_u32() == 2, "declared permission count mismatch");
    (void)response.read_string(); (void)response.read_string();
    require(response.exhausted(), "package response has unexpected trailing data");

    atl::binder::Transaction permission_request;
    permission_request.code = atl::android::framework_txn::kCheckPermission;
    permission_request.data.write_string("android.permission.CAMERA");
    auto permission_response = manager.transact("permission", permission_request);
    require(permission_response.read_i32() == 0 && permission_response.read_u32() == 1,
            "granted permission was not exposed");

    atl::binder::Transaction connectivity_request;
    connectivity_request.code = atl::android::framework_txn::kGetConnectivity;
    auto connectivity_response = manager.transact("connectivity", connectivity_request);
    require(connectivity_response.read_i32() == 0 && connectivity_response.read_u32() == 1,
            "INTERNET permission should be install-time granted");

    atl::binder::Transaction input_request;
    input_request.code = atl::android::framework_txn::kPollInput;
    auto input_response = manager.transact("input", input_request);
    require(input_response.read_i32() == 0 && input_response.read_u32() == 1,
            "input service did not return queued event");
    require(input_response.read_u32() == static_cast<std::uint32_t>(atl::input::Action::down),
            "input action mismatch");
    require(input_response.read_u32() == static_cast<std::uint32_t>(atl::input::Source::touch),
            "input source mismatch");
    require(input_response.read_i32() == 0 && input_response.read_u32() == 3,
            "input pointer/key fields mismatch");

    atl::binder::Transaction audio_request;
    audio_request.code = atl::android::framework_txn::kGetAudioQueueState;
    auto audio_response = manager.transact("audio", audio_request);
    require(audio_response.read_i32() == 0 && audio_response.read_u64() == sizeof(samples),
            "audio queue state mismatch");
    require(audio_response.read_u64() == 0, "empty audio input queue should report zero bytes");

    atl::binder::Transaction clock_request;
    clock_request.code = atl::android::framework_txn::kReadClock;
    auto clock_response = manager.transact("clock", clock_request);
    require(clock_response.read_i32() == 0, "clock status failed");
    require(clock_response.read_u64() > 0 && clock_response.read_u64() > 0,
            "clock service returned invalid values");

    std::cout << "Framework service facade tests passed (host-local Binder contract only)\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
