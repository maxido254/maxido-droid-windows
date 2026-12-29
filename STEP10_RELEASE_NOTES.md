# Step 10 package notes

This update advances the Windows porting foundation; it does not deliver a
finished Android runtime.

## Included changes

- Reworked `probe.py` to consume CMake's `compile_commands.json`, retain the
  ART translation unit's real feature flags and include paths, remove Linux
  host include paths/identity defines, and add a Windows ABI preflight.
- Added `compat/win_types.h` to establish ART's 32-bit POSIX `pid_t` before
  MinGW CRT/winpthreads headers, while keeping Windows-native identifier types
  separate. It also imports the Windows pthread/TLS and allocator declarations.
- Added `compat/win_aligned_alloc.h`, a paired allocation API using
  `_aligned_malloc` and `_aligned_free`. It must not be mixed with ordinary
  `free()`; ART call-site conversion remains outstanding.
- Added PID, pthread/TLS, aligned-allocation, memory-map, and zlib/LZ4 smoke
  tests. The compression test round-trips data through both libraries.
- Expanded the Windows GitHub Actions workflow to run cross-compile checks and
  native Windows smoke tests. It must be run on GitHub Actions to validate the
  Windows compiler/runtime branches.
- Added the Step 9 error log under `reports/` and updated the porting status.

## Checks completed in this editing session

- `python -m unittest -v tests_probe.py` — passed (2 tests).
- `python tests.py` — passed (5 interpreter checks).
- Linux pthread/TLS/aligned-allocation smoke test — passed.
- Linux zlib/LZ4 compression round-trip — passed.
- Python bytecode compilation — passed.
- YAML parsing of all three workflow files — passed.

## Not yet proven

- The MinGW 32-bit `pid_t` preflight has not run on a Windows/MinGW runner in
  this session.
- The Windows memory-map, pthread/TLS, and aligned-allocation executables have
  not run on Windows in this session.
- No complete ART Windows translation unit build or link has succeeded yet.
- ART's uses of `posix_memalign` still need call-site-specific paired
  deallocation changes; `win_aligned_alloc.h` is not a global drop-in shim.
- No ART runtime has started on Windows, so the `Hello from ART` milestone
  remains open. No arbitrary APK, TikTok, or Payback 3 compatibility is claimed.
