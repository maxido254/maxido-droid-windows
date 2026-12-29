# APK Runner — Windows-native host and Android runtime foundations

**Target:** Windows 10/11 x64, native Win32 process, built with Visual Studio 2022, the Windows SDK, CMake and vcpkg. The intended product does not use WSL, Wine or a Linux host runtime.

## Build on Windows

Install Visual Studio 2022 (Desktop development with C++), CMake and vcpkg. Set `VCPKG_ROOT` if vcpkg is not installed at `C:\vcpkg`.

```powershell
.\windows_native\build.ps1 -Configuration Release
```

Or configure manually:

```powershell
cmake -S windows_native -B build/windows-native -A x64 `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows -DBUILD_TESTING=ON
cmake --build build/windows-native --config Release --parallel
ctest --test-dir build/windows-native -C Release --output-on-failure
```

The vcpkg manifest installs zlib. Keep `libz.dll` beside every executable that uses APK inspection; the CI artifact includes this runtime dependency. D3D11, DXGI, XAudio2 and Winsock use Windows SDK/system libraries.

## Tools

- `apk-runner.exe`: native Win32 APK inspection and host-side staging interface. It does not launch APKs yet.
- `apk-inspect.exe <app.apk>`: inspect package metadata, manifest, DEX and ABI inventory.
- `apk-package.exe install <app.apk> <root>` / `uninstall <package> <root>` / `list <root>` / `resolve <root> [package]`: stage/remove/list packages and resolve parsed launcher metadata through a host-side catalogue. This is not Binder-backed Android PackageManager.
- `elf-inspect.exe <library.so>`: inspect ELF class, machine/Android ABI, PT_LOAD segments, SONAME and DT_NEEDED metadata.
- `apk-native-audit.exe <app.apk>`: inspect APK native libraries and compare ELF machine to APK ABI folder.
- `apk-native-install.exe <app.apk> <sandbox-root> <preferred-abi> [fallback-abi ...]`: validate and extract one ABI of APK `.so` files into the package-private `lib/<abi>/` directory; reports external dependencies for the future Android linker. This does not execute ELF.

## Runtime foundations currently implemented

- **APK parsing:** ZIP central-directory/local-header validation, CRC checks, Android binary manifest parsing, DEX header/checksum checks including DEX 041 containers, native ABI inventory, and safe package staging.
- **APK assets:** `ApkAssetService` reads files only from the APK `assets/` namespace, validates paths and uses the ZIP reader's decompression/CRC/bounds checks. It is read-only and does not parse compiled `resources.arsc` tables.
- **ELF inspection:** ELF32/ELF64 little-endian metadata parser for ARM32, ARM64, x86 and x86_64 shared objects. It validates headers/program headers and reads PT_LOAD, DT_NEEDED and DT_SONAME. It does not map or execute ELF files.
- **Native library preparation:** selects an explicitly preferred APK ABI, validates each extracted ELF machine against its `lib/<abi>/` directory, rejects unsafe filenames/SONAMEs and duplicate SONAMEs, writes libraries transactionally into the app sandbox, and reports dependencies not bundled in the APK. It is extraction/validation only: Android linker namespaces, relocations, symbol lookup and ARM translation are absent.
- **Package catalogue:** host-side catalogue rebuilds itself from staged `base.apk` files, validates directory/package identity and reparse-point boundaries, supports package queries and resolves extracted MAIN/LAUNCHER activity metadata. This is not Android PackageManager, intent resolution for arbitrary filters, Binder or ActivityManager.
- **Private storage:** package-scoped host files with traversal and Windows-rooted-path checks, exclusive temporary files and atomic replacement; ART host writes are bounded to 64 MiB.
- **Permissions:** package-scoped manifest records. A small allow-list of Android normal permissions (including INTERNET and network-state permissions) is granted at install time; dangerous permissions such as CAMERA remain denied until an explicit grant. This is not Android AppOps or the full permission controller.
- **Clock/lifecycle:** monotonic and wall-clock callbacks plus checked create/resume/pause/stop lifecycle notifications.
- **Networking:** synchronous TCP connect/send/receive/close on Winsock, gated by the package's declared/granted `android.permission.INTERNET`. network bridge buffers are capped at 16 MiB. DNS resolution is not covered by the connect timeout; TLS, UDP, VPN routing, Android NetworkCapabilities and async socket semantics are not implemented. Send may be partial and must be retried by the caller.
- **Input:** bounded event queue and basic Win32 keyboard/mouse/pointer-to-Android key/touch mapping; queued events are accessible through the host bridge callback.
- **Graphics/audio:** native D3D11 host surface with WARP fallback and an XAudio2 PCM16 output adapter. These are Windows primitives, not Android GLES/EGL/Vulkan or AudioTrack/AudioFlinger implementations.
- **ART bridge:** versioned C ABI with host callbacks for clocks, lifecycle, permissions, app-private files, APK assets, TCP and input. The C ABI and host-side callback implementation are tested; there is no ART implementation DLL in this repository.

## What this is not yet

The application still does **not** execute Android APKs. Native library preparation is not ELF loading: PT_LOAD mapping, relocations, symbol resolution, Android linker namespaces, JNI execution and ARM translation are not implemented. The D3D11 surface is not GLES/EGL/Vulkan emulation, and XAudio2 PCM output is not Android AudioTrack/AudioFlinger. Input callbacks are not connected to Android's InputDispatcher. The permission/lifecycle modules are host-side foundations, not Binder, PackageManager, AppOps or Android system services.

The missing critical work remains a real Windows-native ART port, generated Java class layouts, Bionic/POSIX semantic adapters, JNI, the ELF linker/relocation engine, ARM translation, Android framework/Binder services, Android graphics/audio/input integration, and a successful ART `Hello`. Only after those exist can full APK launch tests begin. TikTok and Payback 3 are not verified.

See `PORTING_STATUS.md` for exact milestone status and test evidence.
