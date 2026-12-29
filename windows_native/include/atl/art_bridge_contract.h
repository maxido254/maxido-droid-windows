#pragma once

#include <stddef.h>
#include <stdint.h>

// Stable C ABI between the Windows-native host and a separately built ART
// port. This repository defines and validates the contract; it does not yet
// provide an ART implementation DLL.
#if defined(_WIN32)
#define ATL_ART_CALL __cdecl
#else
#define ATL_ART_CALL
#endif

#define ATL_ART_BRIDGE_ABI_VERSION 1u

enum AtlArtInputValue {
  ATL_ART_INPUT_DOWN = 0,
  ATL_ART_INPUT_UP = 1,
  ATL_ART_INPUT_MOVE = 2,
  ATL_ART_INPUT_CANCEL = 3,
  ATL_ART_INPUT_KEYBOARD = 0,
  ATL_ART_INPUT_MOUSE = 1,
  ATL_ART_INPUT_TOUCH = 2,
  ATL_ART_LIFECYCLE_CREATE = 0,
  ATL_ART_LIFECYCLE_RESUME = 1,
  ATL_ART_LIFECYCLE_PAUSE = 2,
  ATL_ART_LIFECYCLE_STOP = 3,
  ATL_ART_HOST_OK = 0,
  ATL_ART_HOST_INVALID_ARGUMENT = -1,
  ATL_ART_HOST_BUFFER_TOO_SMALL = -2,
  ATL_ART_HOST_IO_ERROR = -3,
  ATL_ART_HOST_PERMISSION_DENIED = -4,
  ATL_ART_POLL_EMPTY = 0,
  ATL_ART_POLL_EVENT = 1
};

#ifdef __cplusplus
extern "C" {
#endif

typedef int32_t AtlArtStatus;
typedef void (ATL_ART_CALL *AtlArtLogFn)(void* context, int32_t level, const char* utf8_message);
typedef uint64_t (ATL_ART_CALL *AtlArtClockFn)(void* context);
typedef uint64_t (ATL_ART_CALL *AtlArtWallClockFn)(void* context);
typedef int32_t (ATL_ART_CALL *AtlArtLifecycleFn)(void* context,
    const char* package_name_utf8, uint32_t action);
typedef int32_t (ATL_ART_CALL *AtlArtPermissionFn)(void* context,
    const char* package_name_utf8, const char* permission_utf8);
typedef int32_t (ATL_ART_CALL *AtlArtReadPrivateFileFn)(void* context,
    const char* package_name_utf8, const char* relative_path_utf8,
    uint8_t* output, uint64_t capacity, uint64_t* bytes_read);
typedef int32_t (ATL_ART_CALL *AtlArtWritePrivateFileFn)(void* context,
    const char* package_name_utf8, const char* relative_path_utf8,
    const uint8_t* input, uint64_t input_size);
typedef int32_t (ATL_ART_CALL *AtlArtRemovePrivateFileFn)(void* context,
    const char* package_name_utf8, const char* relative_path_utf8);
typedef int32_t (ATL_ART_CALL *AtlArtReadAssetFn)(void* context,
    const char* package_name_utf8, const char* relative_asset_path_utf8,
    uint8_t* output, uint64_t capacity, uint64_t* bytes_read);
typedef int32_t (ATL_ART_CALL *AtlArtTcpConnectFn)(void* context,
    const char* package_name_utf8, const char* host_utf8, uint32_t port,
    uint32_t connect_timeout_ms, uint32_t io_timeout_ms, uint64_t* socket_id);
typedef int32_t (ATL_ART_CALL *AtlArtTcpSendFn)(void* context,
    const char* package_name_utf8, uint64_t socket_id,
    const uint8_t* input, uint64_t input_size, uint64_t* bytes_sent);
typedef int32_t (ATL_ART_CALL *AtlArtTcpReceiveFn)(void* context,
    const char* package_name_utf8, uint64_t socket_id,
    uint8_t* output, uint64_t capacity, uint64_t* bytes_read);
typedef int32_t (ATL_ART_CALL *AtlArtTcpCloseFn)(void* context,
    const char* package_name_utf8, uint64_t socket_id);
typedef int32_t (ATL_ART_CALL *AtlArtPollInputFn)(void* context,
    uint32_t* action, uint32_t* source, int32_t* key_code,
    uint32_t* pointer_id, float* x, float* y, uint32_t* meta_state);
typedef int32_t (ATL_ART_CALL *AtlArtBinderTransactFn)(void* context,
    const char* package_name_utf8, const char* service_name_utf8, uint32_t transaction_code,
    const uint8_t* request, uint64_t request_size, uint8_t* reply,
    uint64_t reply_capacity, uint64_t* reply_size);
typedef int32_t (ATL_ART_CALL *AtlArtQueueAudioFn)(void* context,
    const char* package_name_utf8, uint32_t sample_rate, uint16_t channels,
    const int16_t* interleaved_samples, uint64_t sample_count);
typedef int32_t (ATL_ART_CALL *AtlArtReadAudioInputFn)(void* context,
    const char* package_name_utf8, float* output, uint64_t output_capacity_samples,
    uint64_t* samples_read, uint32_t* sample_rate, uint16_t* channels);

typedef void* (ATL_ART_CALL *AtlArtResolveGraphicsProcFn)(void* context, const char* symbol_utf8);
typedef uintptr_t (ATL_ART_CALL *AtlArtGetNativeWindowFn)(void* context);
typedef int32_t (ATL_ART_CALL *AtlArtPresentGraphicsFn)(void* context);

enum AtlArtGraphicsBackend {
  ATL_ART_GRAPHICS_NONE = 0,
  ATL_ART_GRAPHICS_ANGLE_EGL = 1,
  ATL_ART_GRAPHICS_D3D11_HOST = 2,
  ATL_ART_GRAPHICS_VULKAN_LOADER = 3
};

typedef struct AtlArtGraphicsApiV1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint32_t backend;
  void* context;
  AtlArtResolveGraphicsProcFn resolve_egl;
  AtlArtResolveGraphicsProcFn resolve_gles;
  AtlArtResolveGraphicsProcFn resolve_vulkan;
  AtlArtGetNativeWindowFn get_native_window;
  AtlArtPresentGraphicsFn present;
} AtlArtGraphicsApiV1;

// read_private_file returns ATL_ART_HOST_OK on success. On BUFFER_TOO_SMALL,
// bytes_read is the required buffer size. write/remove return HOST_OK on
// success. poll_input returns ATL_ART_POLL_EVENT, ATL_ART_POLL_EMPTY or a
// negative ATL_ART_HOST_* error. TCP callbacks require the package's INTERNET
// permission to be declared and granted. They expose plain TCP only: TLS,
// Android Network, VPN and asynchronous socket semantics are not implemented.
// read_asset reads only assets/ entries, not compiled res/ resources.
// notify_lifecycle accepts CREATE, RESUME, PAUSE and STOP in valid order.
// binder_transact uses the host-local bounded Parcel format, not Android kernel Binder wire format.
// queue_audio accepts interleaved PCM16; it feeds the Windows audio output queue, not AudioFlinger.
// read_audio_input returns normalized interleaved float PCM and requires RECORD_AUDIO permission.
// graphics optionally exposes host EGL/GLES/Vulkan dispatch and a native window handle;
// it does not emulate Android SurfaceFlinger, gralloc, ANativeWindow or Android Vulkan WSI.
typedef struct AtlArtHostApiV1 {
  uint32_t struct_size;
  uint32_t abi_version;
  void* context;
  AtlArtLogFn log;
  AtlArtClockFn elapsed_realtime_nanos;
  AtlArtPermissionFn permission_granted;
  AtlArtReadPrivateFileFn read_private_file;
  AtlArtWritePrivateFileFn write_private_file;
  AtlArtRemovePrivateFileFn remove_private_file;
  AtlArtPollInputFn poll_input;
  AtlArtTcpConnectFn tcp_connect;
  AtlArtTcpSendFn tcp_send;
  AtlArtTcpReceiveFn tcp_receive;
  AtlArtTcpCloseFn tcp_close;
  AtlArtReadAssetFn read_asset;
  AtlArtWallClockFn wall_time_millis;
  AtlArtLifecycleFn notify_lifecycle;
  AtlArtBinderTransactFn binder_transact;
  AtlArtQueueAudioFn queue_audio;
  AtlArtReadAudioInputFn read_audio_input;
  const AtlArtGraphicsApiV1* graphics;
} AtlArtHostApiV1;

typedef struct AtlArtLaunchRequestV1 {
  uint32_t struct_size;
  const char* apk_path_utf8;
  const char* package_name_utf8;
  const char* activity_name_utf8;
  const char* app_data_directory_utf8;
  uint32_t target_sdk;
} AtlArtLaunchRequestV1;

typedef AtlArtStatus (ATL_ART_CALL *AtlArtInitializeFn)(const AtlArtHostApiV1* host,
    const char* runtime_root_utf8, char* error_utf8, uint64_t error_capacity);
typedef AtlArtStatus (ATL_ART_CALL *AtlArtStartAppFn)(const AtlArtLaunchRequestV1* request,
    char* error_utf8, uint64_t error_capacity);
typedef AtlArtStatus (ATL_ART_CALL *AtlArtStopAppFn)(const char* package_name_utf8,
    char* error_utf8, uint64_t error_capacity);
typedef void (ATL_ART_CALL *AtlArtShutdownFn)(void);

typedef struct AtlArtBridgeV1 {
  uint32_t struct_size;
  uint32_t abi_version;
  AtlArtInitializeFn initialize;
  AtlArtStartAppFn start_app;
  AtlArtStopAppFn stop_app;
  AtlArtShutdownFn shutdown;
} AtlArtBridgeV1;

typedef const AtlArtBridgeV1* (ATL_ART_CALL *AtlGetArtBridgeV1Fn)(uint32_t requested_abi_version);

#ifdef __cplusplus
}  // extern "C"

namespace atl::runtime {

// Returns false and fills reason if a loaded bridge does not satisfy the
// required v1 ABI. It does not prove the implementation is correct or safe.
[[nodiscard]] bool validate_art_bridge(const AtlArtBridgeV1* bridge, const char** reason) noexcept;

}  // namespace atl::runtime
#endif
