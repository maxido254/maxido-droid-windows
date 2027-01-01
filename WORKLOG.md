# Debug work log

## Supplied Step 9 errors

The uploaded error report contains 192 diagnostic entries. Its largest groups:

- `pid_t should fit in 32 bits`: 66 occurrences.
- `java.lang.Class.clinitThreadId size check`: 59 occurrences.
- `File and symbols only for use within libart`: 14 occurrences.
- `pthread_key_t` unavailable: 8 occurrences.
- Missing `sys/resource.h`: 4 occurrences.
- Missing `zlib.h`: 3 occurrences.
- Missing `sys/ucontext.h`: 3 occurrences.

See `reports/step9-error-groups.md` for every group.

## Newly fixed project/CI defects

- The workflow expected `atl/build/compile_commands.json` to contain ART source
  commands even though upstream's CMake target launches the separate ART Make
  build as a custom command. It now wraps that real build with Bear and checks
  for captured ART core translation units.
- The probe now has a persistent object-output directory, more accurate
  platform-define filtering, explicit missing-include errors and report-folder
  creation.
- `tests.py` had import-time side effects that caused unittest discovery to
  fail; its executable suite is now guarded by `if __name__ == '__main__'`.
- CI runs `compileall`, unittest discovery and the interpreter smoke tests.
- `Main.java` now reports the actual `java.vm.name`; it labels the VM ART only
  when it identifies as Dalvik. This prevents desktop OpenJDK execution from
  being misreported as an ART milestone.
- The Linux ART workflow now fails early if it cannot locate an executable
  `dalvikvm` or boot-classpath JARs, and it requires the ART/Dalvik identity in
  the smoke-test output.
- Added a runtime-identity unit test; all 8 discovered unit tests pass locally.

## Limits

The original Windows ART portability errors cannot be reproduced in this
container because no MinGW cross compiler/Windows runner is installed. The
uploaded project also does not include ART's source tree. No result in this
work log should be read as proof that ART runs on Windows or that TikTok or
Payback 3 works. The current ART workflow is Linux-hosted and was not executed
in this session.


## 2026-12-29 — native APK inspection stage

- Added a C++20 ZIP/APK reader using zlib raw-DEFLATE support.
- Added Android binary XML manifest parsing with UTF-8 and UTF-16 string pools.
- Added package, launcher activity, SDK, permission, DEX magic and native ABI reporting.
- Added an APK inspection UI action and a separate `apk-inspect` CLI.
- Added vcpkg manifest dependency and expanded Windows MSVC CI.
- Tested GCC 14, Clang 17, ASan/UBSan, CTest, Python unittests and DEX samples.
- ART is still not integrated; this stage does not execute APKs.

- Hardened binary manifest attribute namespace handling and chunk bounds.
- Added DEX header/version/endian/file-size/map bounds and Adler-32 validation, including DEX 041 120-byte headers and multi-logical-header container traversal.
- Moved Win32 APK inspection to the native CRT thread wrapper and marshalled completion back through a private Win32 message.


## 2026-12-29 — ZIP/XML parser hardening and final portable verification

- Added ZIP local/central version, flags, methods, CRC and size consistency checks.
- Added support for optional ZIP data descriptors and validated descriptor CRC/sizes.
- Enforced central-directory boundaries and rejected unsupported ZIP64/newer extensions.
- Corrected valid zero-length raw-DEFLATE handling.
- Added strict UTF-8 length/continuation/code-point checks and UTF-16 surrogate validation.
- Ensured legacy DEX map lists stay within their declared data section.
- GCC 14 and Clang 17 strict-warning builds (`-Werror`) passed; CTest 1/1 passed on both.
- AddressSanitizer/UndefinedBehaviorSanitizer CTest passed (1/1).
- Python unit tests passed (14/14); DEX interpreter regression samples passed (5/5).
- No Windows MSVC build or ART-on-Windows execution was available in this session.


## 2026-12-29 — Package staging increment

- Added manifest versionCode/versionName reporting.
- Added safe package-name validation before using package IDs as filesystem components.
- Added validated APK staging (`base.apk`, metadata, per-package data directory), copied-file revalidation and atomic replacement/rollback.
- Added staged package removal with symlink/path traversal rejection.
- Added `apk-package` CLI and the Win32 “Stage APK (not launch)” background action.
- Verification: GCC 14 C++20 build passed; CTest 1/1 passed; Python unittest 14/14 passed. Native MSVC/Win32 execution has not been run here.

- Re-ran Clang 17 strict-warning build and CTest after adding staging: passed. Updated code compiled with GCC 14 `-Werror` and CTest passed. The updated staging code sanitizer build timed out; no sanitizer pass is claimed for this increment.


## 2026-12-29 — Android host service bridge expansion

- Added a read-only APK asset service for validated `assets/` ZIP entries and wired it into the ART host C ABI; path traversal, missing entries and undersized output buffers are tested.
- Added wall-clock and ordered app lifecycle callbacks (CREATE/RESUME/PAUSE/STOP), serialized across host callback threads.
- Added synchronous TCP connect/send/receive/close callbacks over the Windows Winsock service; connect/send/receive require the package's declared and granted INTERNET permission, and close remains available after revocation.
- Added a bounded C ABI payload policy (16 MiB network buffers, 64 MiB private file writes).
- Added Android install-time auto-grant handling for a small allow-list of normal permissions; dangerous permissions remain denied until explicitly granted.
- Added loopback integration coverage through the actual host C callbacks, including permission denial/revocation and socket cleanup.
- GCC 14 and Clang 17 strict-warning C++20 builds passed; CTest 8/8 passed under each compiler.
- GCC AddressSanitizer/UndefinedBehaviorSanitizer build and CTest 8/8 passed.
- Python unittest discovery 16/16 passed; DEX regression samples 5/5 passed.
- No native MSVC Windows build, ART execution, JNI run, native ELF loading, ARM translation or real APK launch was performed. The new services are host bridge foundations, not proof of Android app compatibility.

## 2027-01-01 — ARM64 integer and control-flow expansion

- Expanded the Blood ARM64 interpreter and C++ reference interpreter with shifted-register ADD/SUB, logical shifted-register operations (including inverted operands and ANDS/BICS flag updates), NZCV-based B.cond, and TBZ/TBNZ branches.
- Extended the Windows x64 first-tier JIT for shifted-register arithmetic/logical operations, inversion and ROR; added differential coverage for its interpreter fallback on B.cond/TBZ/TBNZ.
- Added C ABI host differential tests comparing Blood DLL CPU state, NZCV, PC and retired instruction counts with the C++ interpreter.
- Blood Windows x64 CI (push run 53172858641 and PR run 53172864701): 14/14 package tests passed; Blood DLL/header built; C ABI/adapter/differential smoke passed; synthetic ET_DYN and x64 JIT smoke checks passed.
- Windows-native MSVC x64 workflow (run 53172722672): build passed; CTest 18/18 passed; Python unit suite 16/16 passed. General test workflow 53172858644 passed 16 Python/Dex tests.
- Limits remain: the Blood DLL is an interpreter, the x64 JIT covers only a subset and falls back for unsupported operations, the ELF runner stops at the SVC host boundary, and the Blood backend is not wired into ART/JNI APK native-library loading. No real Android APK launch or Windows ART execution is claimed.

## 2027-01-01 — ARM64 integer data-processing expansion

- Added CSEL/CSINC/CSINV/CSNEG, MADD/MSUB, UDIV/SDIV and LSLV/LSRV/ASRV/RORV to the Blood interpreter and C++ reference interpreter.
- Added known-answer tests for conditional-select results, 32-bit signed/unsigned division, divide-by-zero behavior, multiply-accumulate and 64-bit RORV wraparound.
- Added a Windows x64 JIT fallback regression for the same instruction families; these operations currently route one instruction at a time through the tested C++ reference interpreter rather than being emitted as native x64.
- Blood push/PR CI on code head `cdd2e40`: 14/14 Blood package tests passed; Windows Blood DLL build, C ABI host differential tests, synthetic ET_DYN execution and JIT smoke passed.
- Windows-native MSVC build on `cdd2e40`: all targets compiled; CTest reported 17 passed, 1 intentionally skipped (18 total, 0 failed). The Python smoke step exposed the runner selecting JDK 8, which does not support the `javac --release` option.
- Pinned Temurin JDK 17 in both Windows workflows. The follow-up general test run `53180912395` passed. The rerun Windows-native workflow `53180899500` passed the Python 16/16 suite, built all native targets, and passed CTest with 17 passed and one intentionally skipped (18 total, zero failures).
- Limits remain: Blood is a bounded interpreter DLL, the x64 JIT emits only a subset and falls back for unsupported operations, the ELF runner stops at the SVC host boundary, and ART/JNI/Bionic/syscall/Binder integration remains incomplete. No real Android APK launch is claimed.

## 2027-01-01 — ARM64 logical-immediate bitmasks

- Added AArch64 logical-immediate decoding for AND/ORR/EOR/ANDS to the C++ reference interpreter and Blood ARM64 interpreter.
- The bitmask decoder derives element size, rejects reserved encodings and invalid 32/64-bit combinations, rotates the selected run of ones within the element, and replicates it across the register width.
- ANDS logical-immediate updates N/Z and clears C/V as required; ordinary logical-immediate forms preserve NZCV.
- Added known-answer coverage for replicated/rotated 64-bit masks, 32-bit ANDS flags, and fail-closed handling of a reserved bitmask. Added JIT fallback and actual Blood DLL-vs-C++ differential coverage.
- Blood 0.0.26 push run `53181733130` and PR run `53181739114`: 14/14 package tests passed, DLL/header built, and the host C ABI differential test passed for logical-immediate operations.
- Windows-native MSVC run `53181678996`: all targets built; CTest reported 17 passed and one intentionally skipped (18 total, zero failures). Python unit tests passed 16/16 with the JDK 17 workflow setup. General workflow `53181733027` passed.
- Limits remain: the x64 JIT falls back to the C++ interpreter for logical-immediate operations; Blood remains an interpreter DLL, and Android ART/JNI/Bionic/syscall/complete linker/Binder integration and a real APK launch are still absent.

## 2027-01-01 — ARM64 extended-register ADD/SUB

- Added AArch64 extended-register ADD/SUB W/X forms in the C++ reference interpreter and Blood interpreter, supporting UXTB/UXTH/UXTW/UXTX and SXTB/SXTH/SXTW/SXTX extension, optional left shifts up to four, and NZCV-setting variants.
- Preserved the architectural SP rules for the extended-register class: SP is permitted as the left and destination register when flags are not written; Rm remains the zero register when encoded as 31.
- Added known-answer tests covering UXTW, SXTW #2, UXTB #1, SXTH, W-width flags, SP update and rejection of an invalid shift. Added x64 JIT fallback and actual Blood DLL-vs-C++ state/NZCV/PC/retired-count differential tests.
- Blood push run `53182249087` and PR run `53182254260`: 14/14 package tests passed; DLL/header built; Blood DLL C ABI differential suite and synthetic ET_DYN/JIT smoke tests passed.
- Windows-native MSVC run `53182249066`: all targets built; CTest reported 17 passed and one intentionally skipped (18 total, zero failures); Python suite passed 16/16 with Temurin JDK 17. General test run `53182249068` passed.
- Limits remain: the x64 JIT uses its tested interpreter fallback for extended-register ADD/SUB; Blood remains a bounded interpreter DLL; ART/JNI/Bionic/syscall/complete Android linker/Binder integration remains incomplete. No real APK launch is claimed.

## 2027-01-01 — ARM64 ADC/SBC carry-chain arithmetic

- Added ADC/ADCS/SBC/SBCS W/X instructions to the Blood interpreter and C++ reference interpreter. Carry-in is taken from NZCV.C, subtraction uses the architectural inverted-operand/no-borrow formulation, and flag-setting forms update N/Z/C/V.
- Added chained known-answer tests covering carry-in preservation for ADC, signed overflow/carry behavior for ADCS, borrow propagation for SBC, W-width SBCS flags, and fail-closed rejection when a reserved instruction bit is set.
- Added JIT fallback and actual Blood DLL-vs-C++ tests comparing result registers, NZCV, PC and retired instruction count.
- Blood push run `53183151929` and PR run `53183156698`: 14/14 package tests passed, DLL/header built, and the host C ABI differential sequence passed.
- Windows-native MSVC run `53183151967`: all native targets built; CTest reported 17 passed and one intentionally skipped (18 total, zero failures); the ARM64 reference interpreter and x64 JIT tests passed; Python suite passed 16/16 with Temurin JDK 17. General workflow `53183151875` passed.
- The decoder also validates reserved low bits for ADC/SBC; malformed encodings fail closed. Limits remain: the x64 JIT uses interpreter fallback for these families; bitfield/SIMD/FP/atomic instructions, Android syscalls, Bionic/ART/JNI, full linker and Binder integration remain incomplete. No real APK launch is claimed.

## 2027-01-01 — Bounded AArch64 Linux SVC host bridge

- Added a separate `LinuxSyscallDispatcher` for the diagnostic ELF runner; it services only AArch64 Linux syscall numbers for stdout/stderr `write`, `getpid`, `gettid`, realtime/monotonic `clock_gettime`, host-OS `getrandom`, `exit` and `exit_group`.
- Guest pointers and lengths are range-checked against the mapped guest memory span; transfers are capped at 1 MiB; unsupported file descriptors, clocks, or syscall numbers return Linux-style negative errno values, including `-ENOSYS`.
- `arm64-elf-run` keeps stop-at-SVC/BRK behavior by default. The explicit `--linux-syscalls` option recognizes SVC #0, dispatches the call, restores the guest running state, and resumes at the already advanced PC. Exit syscalls propagate the guest exit code to the host process.
- Windows Blood/JIT smoke test runs a synthetic AArch64 ET_DYN with `MOVZ X8,#93; MOVZ X0,#0; SVC #0`. Both Blood and x64 JIT retired three guest instructions and exited with status 0. Blood push `53184315245` and PR `53184320798` passed; Blood package tests were 14/14 and host C ABI differential tests passed.
- Windows MSVC run `53184315243` passed all native targets and CTest: 18 passed, one Blood DLL entry intentionally skipped (19 total, zero failures). `arm64-linux-syscall-tests`, ARM64 interpreter and x64 JIT tests passed; Python suite passed 16/16. General workflow `53184315233` passed.
- This subset is intentionally not described as Android syscall emulation. Missing calls include read/open/close, `brk`/`mmap`/`mprotect`, futex, signals, ioctl, sockets, thread/process creation and the broader Bionic/kernel contract. No ART, JNI native library loading, Binder driver or APK launch is provided.
