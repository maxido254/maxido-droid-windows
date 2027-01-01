# Blood translation runtime

This package is the Blood-native ARM64 execution component for the Windows Android
translation layer. It exports a narrow C ABI so the existing Win32 host can call it
without depending on Blood source-level internals. The native host also contains a
separate Windows x64 basic-block JIT for the core integer subset.

## Scope of this increment

- Explicit 280-byte little-endian guest CPU state.
- Bounds-checked AArch64 instruction fetch and guest memory accesses.
- MOVZ/MOVK; ADD/SUB immediate, shifted-register and extended-register arithmetic with NZCV updates; ADC/ADCS/SBC/SBCS carry-chain arithmetic with NZCV;
  AND/ORR/EOR/ANDS logical-immediate bitmasks and shifted-register logical forms
  (including inverted operands and ANDS/BICS NZCV); CSEL/CSINC/CSINV/CSNEG
  conditional selects; MADD/MSUB multiply-accumulate; UDIV/SDIV signed and
  unsigned division; LSLV/LSRV/ASRV/RORV variable shifts.
- LSL/LSR/ASR shifts for arithmetic and LSL/LSR/ASR/ROR for logical operands.
- B/BL, B.cond, BR/RET, CBZ/CBNZ and TBZ/TBNZ control flow; ADR/ADRP; scalar
  unsigned-offset LDR/STR for 8/16/32/64-bit values; NOP; SVC/BRK host trap boundaries.
- Unsupported instructions and invalid guest memory accesses fail closed.
- C ABI exports: `atl_blood_arm64_abi_version`, `atl_blood_arm64_step`,
  and `atl_blood_arm64_run`.

The Windows host also includes a runtime-generated x64 basic-block compiler
(`atl::arm64::X64Jit`). It emits native x64 for NOP, MOVZ/MOVK, non-flag-setting
ADD/SUB immediate and shifted-register arithmetic, AND/ORR/EOR shifted-register
operations (including inverted operands), and LSL/LSR/ASR/ROR logical shifts,
ADR/ADRP, B/BL and CBZ/CBNZ. Newly supported extended-register ADD/SUB, ADC/ADCS/SBC/SBCS, CSEL-family,
MADD/MSUB, divide and variable-shift instructions currently use the one-instruction
C++ reference fallback,
alongside logical-immediate operations, B.cond, TBZ/TBNZ, flag-setting
arithmetic/logical operations and other unsupported encodings. Blocks use W^X memory
permissions and exact instruction-budget checks. This is a first JIT tier, not full
AArch64 ISA coverage or a persistent block cache. The Blood DLL itself remains a
bounded interpreter and is not yet the full JIT backend. Linux builds do not execute
the Windows x64 machine-code emitter. The ELF host runner can optionally service a small Linux/AArch64 SVC subset after the Blood DLL returns from an SVC trap. It handles only `write` to stdout/stderr, `getpid`, `gettid`, `clock_gettime` for realtime/monotonic clocks, `getrandom`, `exit` and `exit_group`; unknown calls return `-ENOSYS`. This is diagnostic host glue, not a Linux kernel, a security sandbox, Android Bionic or a full syscall ABI. Memory mapping, file I/O, futexes, signals, thread/process creation, JNI, ART, kernel Binder and Android framework integration remain absent.



## SVC diagnostic runner

The default ELF runner still stops at SVC/BRK. Pass `--linux-syscalls` to opt into the bounded host subset; the synthetic Windows CI image executes `exit(0)` through both the Blood DLL and x64 JIT path. This does not make the Blood interpreter a kernel and does not enable APK/JNI execution.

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


The native x64 JIT includes shifted-register ADD/SUB plus AND/ORR/EOR operations with optional operand inversion and LSL/LSR/ASR/ROR shifts. Differential regression tests compare emitted native blocks with the reference interpreter and check 32-bit and 64-bit results. CSEL/CSINC/CSINV/CSNEG, MADD/MSUB, UDIV/SDIV and LSLV/LSRV/ASRV/RORV are now supported by both the Blood interpreter and C++ reference interpreter; the x64 JIT intentionally dispatches these instructions through its tested interpreter fallback. Flag-setting arithmetic and logical instructions also remain interpreter fallback. The Blood DLL remains a bounded interpreter; the separate x64 JIT is currently an ELF diagnostic path, not yet integrated into ART/JNI library loading.
