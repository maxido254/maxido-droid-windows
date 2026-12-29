# APK Runner — Step 21 release notes

## Added

- `NativeLibraryService` chooses an APK ABI from an explicit preference list and extracts only that ABI.
- Each `.so` is validated for safe filename, ELF class/machine, SONAME and DT_NEEDED; ABI-directory mismatches and duplicate SONAMEs are rejected.
- Native libraries are written transactionally into package-private `lib/<abi>/` storage; on a write failure, touched files are rolled back.
- `apk-native-install <apk> <sandbox-root> <preferred-abi> [fallback-abi ...]` exposes library preparation.
- `PackageManagerService` rebuilds a host-side catalogue from staged packages, validates package/directory identity and reparse-point boundaries, supports metadata queries, listing, launcher resolution and uninstall.
- `apk-package list <root>` and `apk-package resolve <root> [package]` added.

## Verification

- GCC 14 Release build of all portable targets: passed.
- CTest: 9/9 passed.
- Python unittest discovery: 16 passed.
- Existing DEX interpreter regression samples: 5/5 passed.
- Separate GCC `-Werror` build reached the environment time limit compiling `package_manager.cpp`; not counted as passed.
- Native MSVC/Windows SDK build and Win32/D3D11/XAudio2 execution: not run in this environment.

## Limits

This is still a Windows-native host and runtime-foundation project, not a completed Android runtime. Native libraries are extracted and inspected but not ELF-mapped, relocated, symbol-bound or executed. ART, JNI, Android linker namespaces, Binder-backed Android PackageManager, ARM translation, Android graphics/audio/input semantics and APK execution remain incomplete. TikTok and Payback 3 have not been launched.
