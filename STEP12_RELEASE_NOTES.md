# APK Runner — Step 12 diagnostic repair package

This is an incremental debugging package, **not a completed Windows Android runtime**.

## Fixes in this round

1. Corrected the ART compiler-command capture pipeline. The upstream CMake target
   launches ART's separate Make build as a custom command; CMake's own compile
   database therefore does not contain those ART files. CI now uses Bear to
   capture the compiler commands from the actual native ART build and fails if
   no core ART translation units were captured.
2. The cross-compile probe can retain generated object files with `--object-dir`
   for inspection. It reports their paths and removes incomplete object files.
3. Tightened compiler-flag handling: Linux/Unix identity macros are stripped
   even when written as `-DNAME=1`, while valid flags such as `-openmp` are kept.
4. Missing `--extra-include-dir` paths now fail explicitly instead of silently
   disappearing from the compile invocation. Report parent directories are
   created automatically.
5. Fixed unittest discovery: `tests.py` previously ran its smoke suite and
   called `sys.exit()` when imported by `python -m unittest`. The test script now
   uses a main guard.
6. CI now compiles Python modules, runs unittest discovery, then runs the DEX
   interpreter smoke suite.
7. Added `reports/step9-error-groups.md` to show the actual diagnostic family
   counts from the supplied Step 9 log.

## Verification performed in this environment

- `python -m compileall -q .`: passed.
- `python -m unittest -v`: 7 tests passed.
- `python tests.py`: all 5 experimental DEX interpreter cases passed.
- Linux pthread/TLS/condition-variable/aligned-allocation smoke test: passed.
- zlib + LZ4 compression/decompression link-and-round-trip test: passed.
- Probe object-generation path using the local Linux C++ compiler: passed and
  emitted a real object file in the requested output directory.
- GitHub Actions YAML files parsed successfully.

## Still not verified or implemented

- This environment has no MinGW cross compiler or Windows execution runner;
  Windows-specific compatibility code and workflow results remain unverified.
- The Bear-captured compiler commands still originate from a Linux ART build.
  They are useful diagnostics, not a Windows-native CMake/Meson/Make configure.
- The Windows ART object probe has not run against the upstream ART source tree.
- Full Steps 10-13 are still incomplete. Steps 14-19 are not implemented.
- The package does not contain the ART source tree; CI retrieves the upstream
  Linux-hosted Android Translation Layer separately.
- No Windows ART runtime, Android Activity UI, ELF/JNI loader, ARM translator,
  graphics/audio/input stack, Android framework services, or end-to-end APK
  launch was produced here.
- TikTok, Payback 3, and arbitrary APKs have not been tested and are not claimed
  compatible.

The next genuine acceptance gate is a Windows-native ART object build and link,
then an ART process that runs `Main.java` and prints `Hello from ART`. Do not
mark the later application milestones as complete before that proof exists.
