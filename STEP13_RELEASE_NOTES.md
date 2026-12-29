# Step 13 — compile/runtime gate hardening

This update does not claim that Step 13 (full Windows compilation) or Steps 14–19
are complete. It closes a validation defect that could otherwise produce false
confidence in later milestones.

## Changes

- `Main.java` now reports the actual `java.vm.name`.
- The program only prints an ART label when the runtime identifies as Dalvik.
- Added `tests_runtime.py` to verify runtime identity and the arithmetic smoke
  result on a desktop JVM.
- Hardened `.github/workflows/art.yml`: require an executable `dalvikvm`, a
  non-empty ART boot classpath, and the ART/Dalvik identity in output.
- Updated project status and documentation to distinguish Linux-hosted ART
  execution from the still-unimplemented native Windows ART target.
- Added `.class` and `main.dex` to `.gitignore`.

## Local verification in this environment

- `python -m compileall -q .`: passed.
- `python -m unittest -v`: 8 passed.
- `python tests.py`: 5 interpreter cases passed.
- Linux pthread/TLS/aligned allocation smoke test: passed.
- Linux zlib/LZ4 compression round-trip: passed.
- `javac --release 8` + desktop `java`: passed and correctly printed the
  OpenJDK VM name (not ART).

## Not verified / not complete

- No MinGW compiler or Windows runner is available in this session.
- The repository does not contain the ART source tree; CI fetches it remotely.
- No native Windows ART object build or runtime link was performed.
- Steps 14–19 remain unimplemented; no Android Activity, JNI/ARM translation,
  graphics/audio/input system, Android service stack, or APK compatibility
  suite has been delivered.
- TikTok and Payback 3 have not been run.
