# APK Runner — Windows-native Android runtime foundations

**Host target:** Windows 10/11 x64, native Win32 process, Visual Studio 2022/MSVC, Windows SDK and CMake. WSL, Wine and a Linux host are not part of the target design.

This repository contains a Windows host, APK package tooling, a versioned ART bridge contract, and experimental runtime foundations. The original host path does **not** contain an ART implementation DLL and cannot execute Android APKs by itself. A separate, optional x86-64 WinAnd backend is documented below; that backend has its own incomplete Android runtime and launch path.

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

The vcpkg manifest installs zlib. **Keep `libz.dll` in the same directory as the downloaded `.exe` files**; the Windows release artifact includes it and the CI job fails if it is missing. Do not copy the executables alone. Winsock, D3D11, DXGI, XAudio2, WASAPI and COM use Windows SDK/system libraries. For the ANGLE adapter, deploy compatible `libEGL.dll` and `libGLESv2.dll` beside the host. Vulkan symbol dispatch requires the system Vulkan loader (`vulkan-1.dll`) and an installed Vulkan runtime/driver. Those optional graphics binaries are not bundled in this source archive.

## Optional x64 WinAnd backend

For a separate Android x86-64 runtime with real ART/framework integration, this repository now provides an optional, pinned WinAnd backend. It builds in its own directory and does not replace or disrupt the existing APK inspector and experimental host tools.

From an x64 Windows Developer PowerShell, install Git, CMake 3.24+, Ninja, Visual Studio C++ tools, and the Windows SDK. The helper fetches checksum-verified LLVM 21.1.8 binaries and their license notices, then uses that same toolchain for compilation and ELF fixtures. Then run:

```powershell
# Build and test the WinAnd/WinAndSys Windows x64 Debug source (no Android image download).
.\scripts\build-winand.ps1

# Build optimized Release binaries when needed.
.\scripts\build-winand.ps1 -Configuration Release

# Optionally attempt Android system-image staging (currently blocked upstream).
.\scripts\build-winand.ps1 -StageAndroidRuntime

# Run an APK only after system staging has completed successfully:
.\scripts\run-winand.ps1 -ApkPath "C:\path\to\app.apk"
```

WinAnd runs x86-64 Android guest code on Windows x64; it does not run ARM64 guest code. The first candidate APK, `com.kenyahistory.library`, contains six DEX files and no APK-native libraries, making it a useful x86-64 test target. Important: the pinned upstream revision currently documents an unresolved AOSP preparation failure at `callq *%gs:0x1d8` in `libart.so`; the source-only build does not produce a runnable Android system. The last completed 51-test core run used LLVM 20.1.8 and passed 44 tests while 7 failed; CI is being corrected to use WinAnd's pinned LLVM 21.1.8 before retesting. The build passing does not make the backend runtime tests pass. Even after the upstream ART preparation blocker is resolved, WinAnd's documented Android window/input, Binder, graphics and ART compiled-code/JIT limitations still apply. See [the backend guide](docs/WINAND_BACKEND.md) for details.

## Tools

- `apk-runner.exe`: Win32 APK inspection and host-side staging UI. It is not yet a full Android app launcher.
- `apk-run.exe <app.apk> <atl_art_runtime.dll> <runtime-root> <app-data-root> [--allow-microphone]`: host launch harness. The supplied DLL must export `AtlGetArtBridgeV1`, `JNI_CreateJavaVM` and `JNI_GetCreatedJavaVMs`. After the bridge accepts the launch request, the harness verifies that a JavaVM is discoverable and stays alive until Enter is pressed. This repository does not supply that ART DLL, so an actual launch is not presently possible from this source tree alone. Microphone access is opt-in: `--allow-microphone` is followed by an explicit `YES` confirmation and still requires the APK to declare `RECORD_AUDIO`.
- `apk-inspect.exe <app.apk>`: inspect package metadata, manifest, DEX and native ABI inventory.
- `apk-package.exe install <app.apk> <root>` / `uninstall <package> <root>` / `list <root>` / `resolve <root> [package]`: safely stage, remove, list and resolve launcher metadata through the host catalogue.
- `elf-inspect.exe <library.so>`: inspect ELF class, machine/Android ABI, PT_LOAD segments, SONAME and DT_NEEDED metadata.
- `apk-native-audit.exe <app.apk>`: compare APK native-library ABI folders with ELF machine types.
- `apk-native-install.exe <app.apk> <sandbox-root> <preferred-abi> [fallback-abi ...]`: extract and validate one APK native ABI into package-private storage. It does not execute those files.

## Runtime components in this increment

### ART and JNI boundary

- `ArtRuntimeHost` securely loads a separately built native bridge module, validates its versioned C ABI, initializes it and forwards app start/stop requests.
- `JniInvocation` resolves the standard `JNI_CreateJavaVM` and `JNI_GetCreatedJavaVMs` exports from the same module. The launch harness checks that the ART bridge exposes a JavaVM after start.
- The test runtime is a mock DLL/shared object. Its tests prove dynamic module loading, bridge calls and JNI symbol plumbing only; they do not prove ART is running.

### ELF and ARM64 guest foundations

- The ELF64 guest-image mapper bounds PT_LOAD mappings, parses dynamic metadata and applies a limited RELA subset for AArch64 and x86_64. Unsupported relocations, DT_REL and text relocations are rejected.
- The original C++ AArch64 interpreter remains as a reference implementation.
- The Windows x64 basic-block JIT emits a tested integer subset, including shifted-register arithmetic, logical operations with optional inversion, and LSL/LSR/ASR/ROR operand shifts. It remains a diagnostic/first-tier compiler with interpreter fallback, not a full ART native-code backend.
- A separate Blood 0.0.26 package (`blood_runtime/`) now implements a bounded AArch64 interpreter core and exports a versioned C ABI. The Windows host can load the Blood DLL, validate its ABI, and adapt the Blood wire-state to the existing `atl::arm64::CpuState` interface.
- The Blood ARM64 interpreter now covers MOVZ/MOVK; ADD/SUB immediate, shifted-register and extended-register arithmetic with NZCV; ADC/ADCS/SBC/SBCS carry-chain arithmetic; shifted and logical-immediate AND/ORR/EOR/ANDS operations; CSEL/CSINC/CSINV/CSNEG; MADD/MSUB; UDIV/SDIV; LSLV/LSRV/ASRV/RORV; B/BL, B.cond, BR/RET, CBZ/CBNZ, TBZ/TBNZ, ADR/ADRP, unsigned-offset byte/halfword/word/doubleword LDR/STR, NOP and SVC/BRK host trap boundaries. Unsupported instructions and invalid encodings fail closed.
- The separate Windows x64 JIT emits native code for a smaller integer subset; ADC/SBC, extended-register, logical-immediate, CSEL-family, MADD/MSUB, division, variable-shift, B.cond/TBZ/TBNZ and flag-setting operations use the tested reference-interpreter fallback. Blood remains an interpreter DLL. Both execution paths can return to the ELF runner at an SVC boundary, but neither is integrated into APK JNI/ART native-library loading.
- These pieces are not a full Android linker or production ARM64 translator. Missing pieces include complete dynamic symbol/hash handling, Android linker namespaces, TLS, IFUNC/IRELATIVE, RELRO, constructors, unwind registration, full relocations, the full AArch64 ISA, SIMD/FP, atomics, exceptions and execution of native code from APKs.

### Blood translation runtime

The first Blood-backed ARM64 execution module is built separately from the host:

```powershell
.\scripts\build-blood-runtime.ps1 -BloodExe C:\path\to\blood.exe
```

The script runs the Blood package tests, builds `atl_blood_runtime.dll` and its generated C header, then compiles and runs a native Windows host smoke test against the DLL. Blood 0.0.26 is pinned in CI by SHA-256. Windows x64 support in Blood 0.x is experimental.

The DLL is not automatically used by `apk-run` to launch APKs. A separate `arm64-elf-run` diagnostic maps an AArch64 ET_DYN image with the existing ELF loader, initializes a bounded guest stack, and executes its entry point through Blood or the x64 JIT:

```powershell
.\build\windows-native\Release\arm64-elf-run.exe .\libguest.so .\build\blood-runtime\atl_blood_runtime.dll --linux-syscalls 1000000
```

This path rejects non-AArch64 images, missing entry points and unresolved dynamic symbols. By default, SVC/BRK stop at the host boundary. The explicit `--linux-syscalls` mode handles only a diagnostic AArch64 Linux subset: `write` to stdout/stderr, `getpid`, `gettid`, `clock_gettime` for realtime/monotonic clocks, `getrandom`, `exit` and `exit_group`; unsupported calls return `-ENOSYS`. It does not implement guest `read`/file descriptors, `brk`/`mmap`/`mprotect`, futexes, signals, process/thread creation, Android-specific syscalls, memory-page permissions or Bionic. This is not a kernel or security sandbox. Shared libraries without an executable entry point still require a real Android linker/JNI loader.

### Binder-style services

- Bounded `Parcel` request/reply format and a thread-safe local `ServiceManager`.
- `HostFrameworkServices` registers package metadata, permission, clock, connectivity, input and audio queue services through the host-local contract.
- This is intentionally **not** Android `/dev/binder`, Binder driver semantics, Android `Parcel` wire compatibility, `servicemanager`, `system_server`, PackageManagerService or ActivityManagerService. Stock APK framework calls cannot use this facade until ART/framework-side proxies are implemented.

### Graphics, audio and input

- D3D11 host window/swap-chain surface with WARP fallback.
- Optional ANGLE EGL/GLES2 DLL loading and symbol resolution, plus an optional Vulkan loader symbol resolver. The graphics callbacks can be provided to the ART host ABI with an HWND-like native window handle.
- These adapters do not implement Android SurfaceFlinger, gralloc/HardwareBuffer, ANativeWindow, Android EGL extensions, Vulkan Android WSI, GPU fence/sync semantics or full extension compatibility.
- XAudio2 PCM16 output pump and WASAPI shared-mode microphone capture pump feed bounded host audio queues exposed to the ART bridge. Microphone capture is disabled unless explicitly allowed and the package has the declared `RECORD_AUDIO` permission.
- Win32 keyboard, mouse and pointer/touch mapping feeds a bounded event queue. The host callback can poll it, but a real Android InputDispatcher and Android window/input semantics remain to be implemented.

### Existing app services

- APK ZIP/manifest/DEX inspection, APK asset reads, package-private files, manifest permission gates, monotonic/wall clock, ordered lifecycle callbacks and permission-gated TCP callbacks.
- Safe APK staging/catalogue, ABI selection and `.so` extraction. These are host-side package tools, not a full Android PackageManager or PackageInstaller.

## Current verification

- GCC 14 C++20 Release configure/build: **passed**.
- GCC CTest: **15/15 passed**.
- Python `unittest discover`: **16 passed**.
- Existing experimental DEX interpreter regression samples: **5 passed**. The Windows workflow now selects Temurin JDK 17 explicitly so the Java runtime-identity smoke test is not run under the runner's legacy JDK 8.
- Blood 0.0.26 Windows x64 runtime: **14/14 package tests passed**, DLL and generated C header built, and the native C++ host matched the C++ reference interpreter on CSEL/MADD/divide/variable-shift, logical-immediate bitmask, extended-register ADD/SUB, and ADC/SBC carry-chain sequences. The synthetic ELF then executed `exit(0)` through the host SVC dispatcher: Blood retired three instructions and exited with status 0; the x64 JIT also retired three instructions, compiled one block, and exited with status 0. Push [53184315245](https://github.com/maxido254/maxido-droid-windows/actions/runs/53184315245) · PR [53184320798](https://github.com/maxido254/maxido-droid-windows/actions/runs/53184320798).
- Native Windows x64 MSVC/Windows SDK build: **passed** (all native tools, runtime foundations, Win32 platform code and test executables compiled). Windows CTest: **18 passed, 1 intentionally skipped (19 total, 0 failed)**; the skipped Blood adapter entry is exercised with the actual DLL by the dedicated Blood workflow. This includes the new `arm64-linux-syscall-tests`. Python unit tests: **16/16 passed**, including the Java runtime-identity check under Temurin JDK 17 (CI [53184315243](https://github.com/maxido254/maxido-droid-windows/actions/runs/53184315243)).

## What is still required for real APK execution

The central missing component is a **real Windows-native ART port**. There is no ART source implementation or `atl_art_runtime.dll` in this repository. The ART-generated `java.lang.Class` layout, Bionic/libc adaptation, thread/runtime integration, Android class libraries/boot image, full JNI implementation and runtime GC/JIT/interpreter behavior must be ported and tested. The host bridge and mock runtime are not substitutes.

The guest ELF loader and AArch64 interpreter are partial experiments and do not execute an Android `.so`. Android Binder kernel semantics, complete Android system services, Android resource framework, graphics/audio/input service integration, and process/thread scheduling are also incomplete. Consequently `apk-run` cannot yet launch an APK from this repository, and TikTok, Payback 3 and other demanding apps have not been tested.

See `PORTING_STATUS.md` for component-by-component status and the precise test evidence.
