# APK Runner — Windows-native porting status

**Target:** Windows 10/11 x64, native Win32/MSVC process. No WSL, Wine or Linux host runtime is part of the final target.

## Requested runtime components

| Component | Current implementation | What is still missing |
|---|---|---|
| 1. Actual ART runtime on Windows | `ArtRuntimeHost` loads a separately supplied DLL exporting `AtlGetArtBridgeV1`; mock-module lifecycle tests pass. | No actual ART source/port or `atl_art_runtime.dll`; no verified ART `Hello` on Windows. |
| 2. JNI implementation | `JniInvocation` resolves/calls `JNI_CreateJavaVM` and `JNI_GetCreatedJavaVMs`; mock tests verify the ABI. | No ART-provided `JNIEnv`/`JavaVM` function tables, native-method registration, JNI refs/exception/thread semantics or Android native library binding. |
| 3. Android ELF linker/relocations | Bounded ELF64 ET_DYN image mapper; limited AArch64/x86_64 RELA relocations; DT_NEEDED and SONAME metadata. | Full symbol/hash/version resolution, dependency graph, Android linker namespaces, TLS, IFUNC/IRELATIVE, RELRO, constructors, unwind, full relocation matrix and code execution are missing. |
| 4. ARM64 instruction translation | Reference C++ interpreter plus a separate Blood 0.0.26 interpreter DLL, versioned C ABI loader and `CpuState` adapter. Blood implements MOVZ/MOVK; ADD/SUB immediate, shifted-register and extended-register arithmetic with NZCV; ADC/ADCS/SBC/SBCS carry-chain arithmetic; shifted and logical-immediate AND/ORR/EOR/ANDS operations; CSEL/CSINC/CSINV/CSNEG; MADD/MSUB; UDIV/SDIV; LSLV/LSRV/ASRV/RORV; B/BL, B.cond, BR/RET, CBZ/CBNZ, TBZ/TBNZ, ADR/ADRP, scalar unsigned-offset LDR/STR (8/16/32/64-bit), NOP and SVC/BRK trap boundaries. The x64 JIT emits a smaller native subset; other instructions use tested one-instruction C++ reference fallback. `arm64-elf-run --linux-syscalls` adds a bounded host-side SVC subset (`write` to stdout/stderr, `getpid`, `gettid`, `clock_gettime`, `getrandom`, `exit`, `exit_group`) for diagnostic ELFs. | Not a production translator or complete Linux/Android runtime: bitfield operations, SIMD/FP, atomics, system registers, exceptions, most load/store modes, full syscall surface, file descriptors, `brk`/`mmap`/`mprotect`, futexes, signals, thread/process creation, Bionic and Android-specific calls remain missing. The x64 JIT uses interpreter fallback for ADC/SBC, extended-register, logical-immediate, CSEL, MADD/MSUB, divide and variable-shift groups. Blood/JIT are not integrated into APK JNI/ART native-library loading. |
  and extended-register operations, plus other unimplemented instructions, fall back one instruction at a time to the reference interpreter. | Not full AArch64 ISA coverage or a production translator: bitfield operations, SIMD/FP, atomics, system registers, exception delivery, most load/store addressing modes, full syscall ABI, concurrency, persistent block cache and performance validation remain. CSEL-family, MADD/MSUB, divide, variable shifts, B.cond and TBZ/TBNZ currently execute through the JIT's reference-interpreter fallback rather than native x64 emission. Blood backend is not yet wired into APK native-library execution. |
| 5. Binder and Android system services | Bounded local Parcel + service registry; package, permission, clock, connectivity, input and audio host-local service endpoints. | Not Android Binder driver/protocol or `servicemanager`; no system_server, true PackageManager/ActivityManager, ContentProvider, JobScheduler, notifications, services, broadcasts or full Android framework. |
| 6. GLES/EGL/Vulkan graphics | Win32 D3D11 surface; optional ANGLE EGL/GLES2 dynamic dispatch; optional Windows Vulkan loader symbol resolver; optional graphics table in ART host ABI. | No Android SurfaceFlinger/gralloc/ANativeWindow, Android EGL extensions, Vulkan Android WSI/ICD translation, buffer/fence synchronization, full GLES/Vulkan extension conformance or ART/app integration. |
| 7. Android audio and input | XAudio2 PCM16 output queue pump, WASAPI shared-mode microphone capture, RECORD_AUDIO opt-in gate, and Win32 keyboard/mouse/pointer mapping with bridge queues. | Not AudioFlinger/AudioTrack/AudioRecord policy, focus/routing/effects, Android InputDispatcher, IME, multi-window input or end-to-end runtime/UI integration. Windows media sources compile in the Windows CI build; physical audio-device behavior remains unverified. |
| 8. Actual APK execution | `apk-run` stages the APK, resolves its launcher, builds host service facades, loads ART bridge/JNI exports, submits a launch request, checks for a JavaVM, and keeps process alive until Enter. | Requires the missing real ART DLL and full Android framework/linker/runtime; no APK has been launched successfully from this repository. |

## Milestones 10–19

| Step | Requirement | Status |
|---|---|---|
| 10 | ART PID size and generated Java class layout | Partial; Win32 process ID boundary is defined, but ART-generated `Class` layout remains unported/unverified. |
| 11 | Threads, aligned memory, TLS and synchronization | Partial; native host primitives exist, but are not integrated into ART. |
| 12 | Windows headers and dependencies | Partial; zlib/APK parsing and Windows build dependencies exist; ART dependency closure including its LZ4/libunwind/Bionic use is not integrated. |
| 13 | Compile all ART/support sources | Not done; ART source is not present and no MSVC build was observed. |
| 14 | Link runtime and implement Windows thread switching/crash handling | Not done; only a host bridge loader exists. |
| 15 | ART prints Hello on Windows | Not done. |
| 16 | Android application screen | Partial; native Win32 manager window and D3D11/ANGLE host surface exist, not Android Activity/SurfaceFlinger. |
| 17 | Android native libraries and ARM translation | Partial; ABI selection/extraction, ELF mapping/limited relocations, a C++ reference interpreter and a Blood-backed ARM64 execution subset with host adapter exist; no APK native-library execution or full Linux/Android syscall ABI; only a separate diagnostic SVC subset exists. |
| 18 | Graphics, audio, keyboard and touch | Partial; host adapters and queues exist; Android service semantics are incomplete. |
| 19 | Android services and APK tests | Partial; host-side package/service facades exist; actual ART/APK launch is not verified. |

## `apk-run` launch sequence

1. Inspect and safely stage the APK.
2. Create package-private storage and register manifest permissions.
3. Register package/permission/clock/connectivity/input/audio host-local services.
4. Create ART host callbacks for storage, assets, permissions, TCP, Binder-style transactions, audio and input.
5. Load the supplied ART bridge DLL and resolve JNI Invocation API exports.
6. Resolve the MAIN/LAUNCHER activity and call `start_app`.
7. Verify `JNI_GetCreatedJavaVMs` reports a JavaVM.
8. Keep the host alive until Enter, then stop the app and unload the bridge.

The launcher is only a harness: without a real ART implementation DLL this sequence stops at DLL loading. The mock runtime proves ABI plumbing only, not Android execution. Microphone capture requires `--allow-microphone`, explicit `YES` consent and a declared `RECORD_AUDIO` permission. It is not silently enabled.

## Verification observed in this session

- GCC 14 C++20 Release build of all portable targets: **passed**.
- GCC CTest: **15/15 passed** (APK inspector, ELF inspector/loader, Android services, input adapter, ART bridge contract/host callbacks, native library service, network, ARM64 interpreter, audio queues, Binder parcel broker, framework facade, runtime/JNI integration, C header).
- Python `unittest discover`: **16/16 passed** (with Temurin JDK 17 selected for the Java runtime-identity smoke test).
- Experimental DEX interpreter regression program: **5 samples passed**.
- Clang 17 strict core runtime library and `apk-run` targets: **passed**; framework service and runtime integration targets built and their focused tests passed (2/2).
- Full aggregate Clang strict build exceeded the session timeout while compiling remaining large legacy test targets; not counted as full Clang suite success.
- GCC strict aggregate build also exceeded the session timeout before completion; not counted as a strict full-suite pass.
- Native Windows x64 MSVC/Windows SDK build of the host tools, runtime foundations, Win32 platform sources and test executables: **passed**. Windows CTest: **17 passed, 1 intentionally skipped (18 total, 0 failed)** (the Blood module is exercised separately with its actual DLL in the dedicated Blood workflow). Physical GPU/audio-device behavior and broad driver compatibility remain unverified.

## Critical limitations

- No ART implementation DLL or complete ART source tree is included.
- JNI is an Invocation API resolver; ART must provide the actual JNI VM/function tables.
- ELF loader and ARM64 CPU are partial guest foundations, not a complete dynamic linker/emulator and not capable of running arbitrary APK native code.
- Binder is a custom host-local Parcel protocol; Android's Binder driver and real framework services are absent.
- ANGLE/Vulkan adapters expose native host symbols but do not translate the full Android graphics stack.
- XAudio2/WASAPI and Win32 event adapters are host primitives; Android AudioFlinger and InputDispatcher are absent.
- The host bridge contract is not an Android framework implementation.
- TikTok, Payback 3 and other APKs have not been executed or compatibility-tested.

The next hard blocker is the actual Windows-native ART port and its generated runtime layouts/dependencies. Until ART executes Java directly inside this Windows process, full APK execution cannot be claimed.

## Optional WinAnd x86-64 backend

An optional, separately built WinAnd backend has been added on the
`integrate/winand-optional-backend` branch. It is not part of the original
`apk-run`/ART-bridge execution path and does not replace the original
experimental ARM64 interpreter. Its build helpers fetch the upstream
[Mubarrat/WinAnd](https://github.com/Mubarrat/WinAnd) source at pinned commit
`c27c112ad0fc3043dcf2697494b1cc60c8c8cb12` into a separate build directory.
Original WinAnd source is MIT-licensed; third-party notices remain with the
upstream source.

- Host: Windows 10/11 x64.
- Guest: Android x86-64 only. This is not ARM64 support.
- Source-only build: available through `scripts/build-winand.ps1`; it does
  not stage Android system images and cannot launch APKs.
- Runtime staging: explicitly opt-in through
  `scripts/build-winand.ps1 -StageAndroidRuntime`.
- APK launch helper: `scripts/run-winand.ps1`, available only after the
  Android image and framework bundle have been staged successfully.
- First candidate: `com.kenyahistory.library`, six DEX files, no packaged
  native libraries. Its DEX bytecode is architecture-neutral, but its Android
  framework/API usage and target SDK 36 compatibility still require a real
  runtime test.

**Known upstream blocker at the pinned revision:** WinAnd's own roadmap says
full AOSP preparation is blocked when the native translation planner encounters
`callq *%gs:0x1d8` in `libart.so`. The source-only Windows test suite is
reported upstream as 58/60, with failures in broker control-section creation
and an Android 17 WindowSession reply-layout assertion. Consequently, the
default integration build avoids AOSP image downloads. This source integration
does not claim that ART is already launchable or that the Kenya History APK
runs. Resolve the upstream planner blocker and the relevant framework/service
tests before treating the backend as an APK-capable build.

See [docs/WINAND_BACKEND.md](docs/WINAND_BACKEND.md) for exact build commands,
architecture, limitations, and licensing/provenance requirements.

## Blood-native ARM64 translation backend

The separate `feature/blood-translation-layer` branch introduces a pinned Blood
0.0.26 package under `blood_runtime/`. It compiles to a Windows x64 DLL and exports
a versioned C ABI. The C++ host loader validates the ABI and can adapt the Blood
wire-state to the existing `atl::arm64::CpuState` interface.

- Blood state is a 280-byte little-endian record with x0-x30, SP, PC, NZCV,
  halt state and retired-instruction count.
- The current instruction subset includes MOVZ/MOVK; ADD/SUB immediate and shifted-register
  arithmetic with NZCV; logical-immediate AND/ORR/EOR/ANDS bitmasks and shifted logical operations including
  inverted operands and ANDS/BICS flags; CSEL/CSINC/CSINV/CSNEG; MADD/MSUB; UDIV/SDIV;
  LSLV/LSRV/ASRV/RORV;
  B/BL, B.cond, BR/RET, CBZ/CBNZ, TBZ/TBNZ, ADR/ADRP, scalar unsigned-offset LDR/STR
  for 8/16/32/64-bit values, NOP and SVC/BRK stop boundaries. Unsupported opcodes fail closed.
- `arm64-elf-run` now maps a standalone AArch64 ET_DYN image, creates a bounded guest
  stack, and executes its entry point through the Blood backend. It rejects unresolved
  symbols and does not supply Android syscalls or dynamic linker namespaces.
- The C++ interpreter remains the reference path. The Blood backend is not yet
  selected by `apk-run` or integrated with Android's JNI `dlopen`/native-library lifecycle.
- Latest Blood Windows x64 push run
  [53184315245](https://github.com/maxido254/maxido-droid-windows/actions/runs/53184315245)
  and PR run
  [53184320798](https://github.com/maxido254/maxido-droid-windows/actions/runs/53184320798)
  succeeded: all 14 Blood package tests passed; DLL/header built; C ABI differential
  tests cover logical-immediate, extended-register and ADC/SBC carry-chain arithmetic;
  synthetic ET_DYN and x64 JIT smoke checks passed.
- Windows-native MSVC run
  [53184315243](https://github.com/maxido254/maxido-droid-windows/actions/runs/53184315243)
  succeeded: all native targets compiled, 18 CTest entries passed and one Blood DLL
  test was intentionally skipped (19 total, zero failures). The new
  `arm64-linux-syscall-tests`, ARM64 interpreter and x64 JIT tests passed. Python
  unit tests passed 16/16 with Temurin JDK 17. General workflow
  [53184315233](https://github.com/maxido254/maxido-droid-windows/actions/runs/53184315233)
  passed.

This is a real Blood implementation milestone, not a claim that the Android
translation layer or APK execution is complete.
