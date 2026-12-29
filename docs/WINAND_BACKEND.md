# Optional WinAnd backend

This repository keeps its original Windows-native APK inspection and experimental
runtime foundations. It can also build a separate, optional WinAnd compatibility
backend under `build/winand-backend`. The backend is not merged into the
existing ART bridge: WinAnd has its own process model, ART integration,
Bionic implementation, framework loader, broker, graphics path, package
launcher, and runtime directory layout.

## Architecture

- Windows host: native Windows 10/11 x64.
- Android guest: x86-64 Android system image and x86-64 guest code.
- ARM64 guest execution: not provided by this backend.
- APKs containing only DEX bytecode do not need APK-native ABI translation,
  but still require Android framework compatibility.
- WinAnd is pinned by the build helper to upstream commit
  `c27c112ad0fc3043dcf2697494b1cc60c8c8cb12` from
  [Mubarrat/WinAnd](https://github.com/Mubarrat/WinAnd). This avoids an
  unreviewed moving upstream revision changing the build inputs.

The pinned upstream README reports that its current test application
(Breezy Weather) can reach Activity resume and pass software-rendered
first-frame and click tests. Its documented limitations include incomplete
Android window/input contracts, partial Binder services, incomplete GPU
interaction, and unverified ART compiled-code/JIT execution. This backend
therefore improves the ART/framework foundation substantially compared with
the original bridge mock, but it is not a general-purpose Android emulator.

## Prerequisites

Run from an x64 Visual Studio Developer PowerShell on Windows 10/11 x64.
Install and expose on `PATH`:

- Git
- CMake 3.24 or newer
- Ninja
- Visual Studio C++ linker and Windows SDK (provided by the Developer shell)
- Network access for the build helper to fetch its pinned LLVM distribution

The source-only build is the default and does not download an Android system
image. This is deliberate: the pinned upstream revision's own roadmap reports
that full AOSP preparation is blocked when its native planner encounters
`callq *%gs:0x1d8` in `libart.so`. The upstream project reports 58/60 passing tests in its full Windows Debug
suite; the two documented upstream blockers are broker control-section
creation and an Android 17 WindowSession reply-layout assertion. This
this repository's earlier 51-test core run using runner LLVM 20.1.8 passed
44 tests and failed 7 (including Bionic/WUGE timeouts, ART-session/ELF/native-
preparation assertions, the CLI validation assertion, and a cw32 test crash).
That result is not a pass. CI is being aligned with WinAnd's own pinned LLVM
21.1.8 distribution before those tests are treated as a stable baseline.
Only the two upstream-documented broker and WindowSession failures are
excluded; the remaining tests stay gating. Debug is the default test
configuration; Release can be selected separately for optimized binaries.

The optional AOSP staging path can be attempted with
`-StageAndroidRuntime`, but it can require substantial free disk space, CPU
time, and network data, and is expected to hit the documented preparation
blocker until the upstream translator supports that instruction. A source-only
build does not create a runnable Android system.

## Build

From the repository root:

```powershell
# Build the Windows x64 WinAnd/WinAndSys source only (no Android image download).
.\scripts\build-winand.ps1  # Debug by default; run the upstream core test baseline

# Build optimized Windows x64 binaries instead:
.\scripts\build-winand.ps1 -Configuration Release

# Explicitly attempt the experimental Android system-image staging path.
# This is currently blocked upstream by libart.so GS-indirect-call preparation.
.\scripts\build-winand.ps1 -StageAndroidRuntime
```

The helper clones WinAnd into `build/winand-backend/_deps/WinAnd` at the
pinned commit, stages the upstream-pinned LLVM 21.1.8 distribution after
verifying its SHA-256 and license-file hashes, and builds into
`build/winand-backend/build`. The same LLVM directory supplies clang-cl,
clang, LLD, llvm-rc, llvm-objdump, and llvm-readobj so fixture generation
and native preparation do not mix toolchain versions. It does not
overwrite or modify the existing `windows_native` source tree or build
directory. Existing WinAnd checkouts with a different remote or uncommitted
changes are rejected rather than overwritten.

## Inspect and run an APK

Use the existing APK inspector first:

```powershell
.\build\windows-native\Release\apk-inspect.exe "C:\path\to\app.apk"
```

Only after Android system staging completes successfully (which is currently blocked upstream):

```powershell
.\scripts\run-winand.ps1 -ApkPath "C:\path\to\app.apk"
```

The helper launches the pinned WinAnd CLI with the built WinAndSys runtime. It refuses to run when the required system framework bundle is absent.
App-specific command-line arguments can be forwarded after `-AppArguments`
when using the helper from PowerShell.

## First target: Kenya History Library

The first test APK inspected in this project is:

- Package: `com.kenyahistory.library`
- Launcher: `com.kenyahistory.library.MainActivity`
- DEX: six files
- Native libraries: none bundled
- Minimum SDK: 24
- Target SDK: 36

The absence of bundled native libraries makes it a useful early x86-64
compatibility target. DEX bytecode itself is architecture-neutral. However,
the APK's target SDK, framework/API use, resources, multidex loading, and
runtime behavior still have to be tested. Do not infer successful execution
from successful APK inspection or successful backend compilation.

## Licensing and provenance

The original WinAnd project identifies its original materials as MIT-licensed
and retains separate notices/licenses for third-party dependencies. This
integration fetches the upstream repository at a fixed commit instead of
copying or flattening its source into this repository. Keep the upstream
`LICENSE.md`, `LICENSING.md`, `THIRD-PARTY-NOTICES.md`, and component
notices with any redistributed WinAnd source or runtime binaries. Do not
relicense third-party material as MIT.

## Compatibility status

The backend is optional and separately built. It does not replace the
original inspector, and it does not make the original experimental ARM64
interpreter complete. Current WinAnd x86-64 limitations include partial
Android Binder/framework services, incomplete Android window and input
contracts, incomplete graphics integration, and unverified ART compiled-code
execution/JIT behavior. Test each APK and record its actual result.
