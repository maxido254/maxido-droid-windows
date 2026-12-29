#include "atl/android_services.h"
#include "atl/apk_asset_service.h"
#include "atl/apk_inspector.h"
#include "atl/art_host_services.h"
#include "atl/audio_service.h"
#include "atl/binder.h"
#include "atl/framework_services.h"
#include "atl/input_adapter.h"
#include "atl/jni_invocation.h"
#include "atl/network_service.h"
#include "atl/package_manager.h"
#include "atl/runtime_loader.h"

#ifdef _WIN32
#include "atl/win_media.h"
#endif

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <chrono>

namespace {
std::string utf8_path(const std::filesystem::path& path) {
  const auto value = path.u8string();
  return std::string(reinterpret_cast<const char*>(value.data()), value.size());
}

bool request_microphone_consent(const atl::apk::ApkSummary& apk, int argc, char** argv,
                                atl::android::PermissionService& permissions) {
  if (argc != 6) return false;
  if (std::string(argv[5]) != "--allow-microphone") {
    throw std::invalid_argument("unknown option; supported optional flag is --allow-microphone");
  }
  const auto declared = std::find(apk.permissions.begin(), apk.permissions.end(),
                                  "android.permission.RECORD_AUDIO");
  if (declared == apk.permissions.end()) {
    std::cerr << "APK does not declare RECORD_AUDIO; microphone remains unavailable.\n";
    return false;
  }
  std::cout << "This APK requests microphone access. Grant RECORD_AUDIO for this run? Type YES: ";
  std::string answer;
  std::getline(std::cin, answer);
  if (answer != "YES") {
    std::cout << "Microphone permission denied.\n";
    return false;
  }
  if (!permissions.grant(apk.package_name, "android.permission.RECORD_AUDIO")) {
    throw std::runtime_error("could not grant declared RECORD_AUDIO permission");
  }
  return true;
}
}

int main(int argc, char** argv) {
  if (argc != 5 && argc != 6) {
    std::cerr << "Usage: apk-run <apk> <atl_art_runtime.dll> <runtime-root> <app-data-root> [--allow-microphone]\n"
              << "Requires an ART bridge DLL exporting AtlGetArtBridgeV1, JNI_CreateJavaVM and JNI_GetCreatedJavaVMs.\n"
              << "Microphone capture is disabled unless --allow-microphone is supplied and confirmed.\n";
    return 2;
  }
  try {
    const std::filesystem::path apk_path(argv[1]);
    const std::filesystem::path runtime_module(argv[2]);
    const std::filesystem::path runtime_root(argv[3]);
    const std::filesystem::path app_data_root(argv[4]);

    const auto initial = atl::apk::inspect_apk(apk_path);
    if (initial.launchable_activities.empty()) {
      throw std::runtime_error("APK manifest has no resolved MAIN/LAUNCHER activity");
    }

    atl::android::PackageManagerService packages(app_data_root / "packages");
    const auto package = packages.install(apk_path);
    atl::android::AppSandbox sandbox(app_data_root / "sandbox", package.info.package_name);
    atl::android::PermissionService permissions;
    permissions.register_manifest_permissions(package.info.package_name, package.info.permissions);
    const bool microphone_allowed = request_microphone_consent(package.info, argc, argv, permissions);

    atl::input::EventQueue input_events;
    atl::android::NetworkService network;
    atl::android::ApkAssetService assets(package.base_apk, package.info.package_name);
    atl::android::AudioOutputQueue audio_output;
    atl::android::AudioInputQueue audio_input;
    atl::binder::ServiceManager binder_services;
    atl::android::HostFrameworkServices framework_services(binder_services, package.info,
        permissions, input_events, audio_output, audio_input);
    atl::runtime::ArtHostServices host(package.info.package_name, sandbox, permissions,
        input_events, network, assets, &binder_services, &audio_output, &audio_input);

    atl::runtime::ArtRuntimeHost runtime;
    runtime.load(runtime_module, *host.api(), runtime_root);
    // Standard JNI Invocation API is resolved from the same ART module. The
    // bridge must have initialized the VM by the time app startup completes.
    atl::jni::JniInvocation jni;
    jni.load(runtime_module);

#ifdef _WIN32
    atl::win::XAudioQueuePump output_pump(audio_output);
    output_pump.start();
    std::unique_ptr<atl::win::WasapiCapturePump> input_pump;
    if (microphone_allowed) {
      input_pump = std::make_unique<atl::win::WasapiCapturePump>(audio_input);
      input_pump->start();
    }
#else
    (void)microphone_allowed;
#endif

    const auto targets = packages.resolve_launcher(package.info.package_name);
    if (targets.empty()) throw std::runtime_error("PackageManager could not resolve a launcher activity");
    const auto& target = targets.front();
    const auto apk_utf8 = utf8_path(package.base_apk);
    const auto data_utf8 = utf8_path(sandbox.data_directory());
    AtlArtLaunchRequestV1 request{};
    request.struct_size = sizeof(request);
    request.apk_path_utf8 = apk_utf8.c_str();
    request.package_name_utf8 = target.package_name.c_str();
    request.activity_name_utf8 = target.activity_name.c_str();
    request.app_data_directory_utf8 = data_utf8.c_str();
    request.target_sdk = package.info.target_sdk.value_or(0);
    runtime.start_app(request);

    atl::jni::JavaVM* vm_list[4]{};
    atl::jni::JSize vm_count = 0;
    const auto jni_status = jni.get_created_vms(vm_list, 4, &vm_count);
    if (jni_status != atl::jni::JNI_OK || vm_count < 1 || vm_list[0] == nullptr) {
      throw std::runtime_error("ART bridge accepted the app but did not expose a created JavaVM through JNI_GetCreatedJavaVMs");
    }

    std::cout << "ART/JNI accepted launch request for " << target.package_name
              << " / " << target.activity_name << " (JavaVM count: " << vm_count << ").\n";
#ifdef _WIN32
    std::cout << "XAudio2 output pump is active.\n";
    if (microphone_allowed) std::cout << "WASAPI microphone capture was explicitly enabled for this run.\n";
#endif
    std::cout << "Press ENTER to stop the application and unload the runtime..." << std::flush;
    std::string ignored;
    std::getline(std::cin, ignored);

    runtime.stop_app(target.package_name);
#ifdef _WIN32
    if (input_pump) input_pump->stop();
    output_pump.stop();
#endif
    runtime.shutdown();
    std::cout << "Application stopped.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "APK launch failed: " << error.what() << "\n";
    return 1;
  }
}
