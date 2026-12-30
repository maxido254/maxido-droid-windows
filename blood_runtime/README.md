# Blood translation runtime

This package is the first Blood-native execution component for the Windows Android
translation layer. It exports a narrow C ABI so the existing Win32 host can call it
without depending on Blood source-level internals.

## Scope of this increment

- Explicit 280-byte little-endian guest CPU state.
- Bounds-checked AArch64 instruction fetch and guest memory accesses.
- MOVZ, ADD/SUB immediate (non-flag-setting), B/BL, CBZ/CBNZ, 64-bit unsigned
  immediate LDR/STR, NOP, and an SVC stop boundary.
- Unsupported instructions and invalid guest memory accesses fail closed.
- C ABI exports: `atl_blood_arm64_abi_version`, `atl_blood_arm64_step`,
  and `atl_blood_arm64_run`.

This is an interpreter core, not a complete ARM64-to-x64 dynamic recompiler. The
existing C++ interpreter remains available as a comparison/reference implementation
until the Blood backend passes differential tests. It does not yet implement Linux
syscalls, Android Bionic, JNI, ART, Binder, or Android framework services.

## Build on Windows

Install Blood 0.0.26 and the native Windows build prerequisites (Clang 16+, lld-link,
Visual Studio C++ Build Tools and Windows SDK). Windows support in Blood 0.x is
experimental.

```powershell
Push-Location .\blood_runtime
blood test
blood build . --emit cdylib --target windows-x64 --emit-header ..\build\blood-runtime\atl_blood_runtime.h -o ..\build\blood-runtime\atl_blood_runtime.dll
Pop-Location
```

The host must check `atl_blood_arm64_abi_version() == 1` before using the module.
All slice arguments are pointer/length pairs; the host must supply valid, disjoint
buffers for CPU state and guest memory.

Blood is pre-alpha. Keep the compiler version pinned and run the ABI proof suite
when upgrading it.
