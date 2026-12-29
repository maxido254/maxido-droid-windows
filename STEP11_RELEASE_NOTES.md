# APK Runner — Step 11 / 13 preparation package

This package is a verified incremental update, **not a completed Windows Android runtime**.

## Changes in this package

- Added `compat/patch_mingw_pid.py` to patch the separate MinGW-w64
  `pthread_compat.h` `pid_t` declaration. The earlier Step 10 pre-include only
  protected the CRT `sys/types.h` declaration and could still conflict with
  winpthreads on 64-bit Windows.
- The patcher refuses unknown header layouts, is idempotent for the supported
  form, discovers the include path from the selected compiler, and runs a
  combined `pid_t`/pthread preflight.
- Extended `probe.py` with `--compile-objects`. In that mode it invokes the
  compiler code generator with `-c`, checks that an object file was actually
  emitted, and reports the selected translation-unit results. The workflow
  now uses this mode.
- Added unit tests for the PID header rewrite and object-compilation arguments.
- Updated the Windows Actions workflow to patch/preflight MinGW before running
  its PID, memory, pthread/TLS, aligned-allocation, zlib and LZ4 tests.
- Follow-up audit corrected the ART compiler-command source: upstream CMake
  invokes ART's separate Make build as a custom command, so CMake's own
  `compile_commands.json` does not contain ART translation units. The workflow
  now wraps the ART build with Bear, verifies that ART core commands were
  captured, and retains successful object files as a workflow artifact.
- Expanded probe tests to cover Linux/Unix host-identity define removal and
  empty/non-ART compile databases. CI now runs the complete Python unittest
  suite and module compilation before the interpreter tests.

## Local verification performed

- `python -m unittest -v tests_probe.py`: 7 tests passed.
- `python tests.py`: all 5 experimental Dex interpreter cases passed.
- GCC pthread/TLS/aligned-allocation smoke test on Linux: passed.
- zlib and LZ4 compression/decompression round-trip smoke test on Linux: passed.

## Not verified / not completed

- No MinGW compiler or Windows execution environment is installed in this
  session. The Windows-specific header patch, memory mapping, pthread/TLS and
  zlib/LZ4 tests have **not** been executed on Windows.
- The ART source tree is not contained in this ZIP; the workflow clones the
  upstream Linux-oriented Android Translation Layer/ART source separately.
- The cross-object probe has not been run. It filters to selected ART core
  source directories and is not yet the full runtime/support-library closure.
- Steps 13 (complete Windows compilation), 14 (runtime linking/thread switching),
  15 (execute Java on Windows ART), 16 (Android Activity UI), 17 (JNI + ARM
  translation), 18 (graphics/audio/input/media), and 19 (Android services and
  APK compatibility testing) remain incomplete.
- TikTok, Payback 3, and arbitrary APKs have not been run and are not claimed
  compatible.
