# Windows compatibility test surface

The headers here are a narrow MinGW/Win32 compatibility experiment, not a
complete POSIX or Bionic implementation. `win_types.h` must be force-included
before all CRT and winpthreads headers when compiling ART: it gives the runtime
POSIX `pid_t` a 32-bit representation, then imports the MinGW POSIX thread,
C allocation, and aligned-allocation declarations while leaving Windows-native
identifier types untouched.

- `sys/mman.h`: anonymous and private file-backed memory allocations, protection
  changes, unmapping and a basic `MADV_DONTNEED` path. `MAP_SHARED` file maps
  are deliberately rejected; do not use this as a drop-in general-purpose mmap.
- `sys/uio.h`: basic sequential `readv`/`writev` wrappers.
- `dlfcn.h`: maps DLL loading and symbol lookup to Win32 loader APIs. Android
  ELF `.so` loading still requires an ELF loader/linker and cannot be handled by
  `LoadLibrary` alone.
- `test_pid.c`: checks 32-bit `pid_t`/`_pid_t` and the Windows `getpid()` ABI.
- `test_mman.c`: page allocation/protection/discard/unmap checks.
- `win_aligned_alloc.h`: explicit paired aligned allocation adapter. ART call
  sites must release these blocks with `art_aligned_free()`; `_aligned_malloc`
  memory must not be passed to ordinary `free()`.
- `test_threads.c`: Win32 POSIX-thread model, TLS, mutex/condition, and paired
  aligned allocation smoke test.
- `dependency_smoke.c`: compiles and links the real Windows zlib and LZ4
  implementations; it is not a substitute for full ART dependency linking.

The CI runner executes these tests on Windows through the MSYS2 MINGW64
runtime. This verifies that the primitive exists; it does not yet change every
upstream ART `posix_memalign`/deallocation pair. Those call sites must be
patched together before the ART target can safely use this adapter.
