# Step 22 — Runtime integration foundations

**Target:** Native Windows 10/11 x64. This increment adds executable host-side foundations for the eight requested areas. It does not deliver a complete Android runtime because no actual ART Windows implementation is available in the repository.

## Added in this increment

- **JNI/runtime launch wiring:** `apk-run` requires a separately built `atl_art_runtime.dll`, loads the versioned `AtlGetArtBridgeV1` interface, resolves the JNI Invocation API exports, starts a manifest MAIN/LAUNCHER target, verifies a created JavaVM, and remains alive until the user presses Enter. The mock runtime integration tests now exercise the start → JNI VM discovery → stop sequence.
- **ELF image mapping:** bounded ELF64 `ET_DYN` PT_LOAD mapping, DT_NEEDED/SONAME parsing and a limited RELA set for AArch64/x86_64. Unsupported dynamic features and relocations fail closed.
- **ARM64 interpreter:** a small instruction subset with register/NZCV state, bounds-checked memory and an instruction budget. It is a bring-up interpreter, not a complete ARM64 emulator or translator.
- **Binder-style services:** six host-local services (package info, permission, clock, connectivity, input and audio) run through bounded Parcel transactions. A new framework service test covers all six. This custom protocol is not Android's Binder driver/wire format.
- **Graphics API contract:** optional `AtlArtGraphicsApiV1` lets a Windows host pass EGL/GLES/Vulkan symbol resolvers and a native-window handle into the ART bridge. `GraphicsHostServices` packages those callbacks around ANGLE/Vulkan host adapters. Android SurfaceFlinger/gralloc/Vulkan WSI remain absent.
- **Audio integration:** output and input queues are exposed to ART callbacks; Windows XAudio2 output and WASAPI microphone capture pumps transfer samples to/from host devices. Capture requires an explicitly confirmed `--allow-microphone` and a declared/granted RECORD_AUDIO permission.
- **Input:** existing Win32 keyboard/mouse/pointer mapping and queue remain available through the ART host callback.

## Validation

- GCC 14 Release full portable build: passed.
- GCC CTest: 15/15 passed.
- Python unit tests: 16/16 passed.
- Existing experimental DEX regression samples: 5/5 passed.
- Clang 17 strict (`-Wall -Wextra -Wpedantic -Werror`) core library and `apk-run` compile: passed; focused framework/runtime integration tests: 2/2 passed.
- The full Clang aggregate and GCC strict aggregate builds hit the session time limit before all tests compiled; they are not reported as passes.
- Windows-only source (`win_graphics.cpp`, XAudio2/WASAPI paths in `win_media.cpp`, Win32 GUI) has not been compiled or executed with MSVC in this session.

## Not completed

Actual ART, complete JNI implementation, full Android ELF dynamic linker, full ARM64 translation, Android kernel Binder and `system_server`, full GLES/EGL/Vulkan compatibility, AudioFlinger/InputDispatcher, and successful execution of real APKs remain incomplete. TikTok and Payback 3 are not tested. The launch harness requires the separately produced real ART DLL, which this repository does not contain.
