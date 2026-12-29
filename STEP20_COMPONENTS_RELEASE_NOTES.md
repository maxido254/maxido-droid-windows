# Step 20 — Runtime host components release notes

This development increment adds missing host services to the Windows-native project. It does not complete the Android runtime or make APK execution available.

## Added

- Read-only `ApkAssetService` for `assets/` ZIP entries, integrated into the C bridge host API.
- TCP connect/send/receive/close host callbacks and a Winsock/POSIX service used for local tests. Network access is gated by the app's declared/granted INTERNET permission.
- Install-time auto-grant behavior for a small allow-list of Android normal permissions; dangerous permissions remain denied by default.
- Wall-clock callback and ordered app lifecycle notifications in the ART bridge C ABI.
- Cross-platform loopback integration tests exercising the C bridge callbacks rather than only direct helper calls.
- Explicit host callback memory limits (16 MiB network buffers; 64 MiB private-file writes).
- Pure-C API-header test now covers the extended host table.
- Strict C prototype fix for `AtlArtShutdownFn(void)` discovered by Clang.

## Verification

- GCC 14 strict build and CTest: 8/8 passed.
- Clang 17 strict build and CTest: 8/8 passed.
- GCC ASan/UBSan build and CTest: 8/8 passed.
- Python unit tests: 16 passed.
- DEX regression samples: 5 passed.

## Not included / still missing

- No ART runtime DLL or ART-on-Windows `Hello`.
- No JNI implementation, Android ELF loading/relocations, Bionic, ARM translation or Android Binder/PackageManager.
- No GLES/EGL/Vulkan translation, AudioTrack/AudioFlinger or Android input dispatcher.
- TCP is not HTTPS: TLS, UDP and Android network-management semantics are not implemented.
- `assets/` access is not compiled resource table support (`res/`/`resources.arsc`).
- No MSVC/Windows runner result was available during this session; the native Windows workflow must still pass.
- TikTok and Payback 3 are not verified.
