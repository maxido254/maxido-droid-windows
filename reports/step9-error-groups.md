# Step 9 diagnostic families

Total diagnostic entries: 192

| Count | Diagnostic |
|---:|---|
| 66 | `static assertion failed: pid_t should fit in 32 bits` |
| 59 | `static assertion failed: java.lang.Class.clinitThreadId size check` |
| 14 | `#error "File and symbols only for use within libart."` |
| 8 | `‘pthread_key_t’ does not name a type` |
| 6 | `‘static void art::Runtime::DoAndMaybeSwitchInterpreter(Action) [with Action = art::Runtime::SetNonStandardExitsEnabled()::<lambda()>]’, declared using local type ‘art::Runtime::SetNonStandardExitsEnabled()::<lambda()>’, is used but never defined [-fpermissive]` |
| 5 | `‘posix_memalign’ was not declared in this scope` |
| 4 | `sys/resource.h: No such file or directory` |
| 3 | `zlib.h: No such file or directory` |
| 3 | `sys/ucontext.h: No such file or directory` |
| 2 | `nativebridge/native_bridge.h: No such file or directory` |
| 2 | `link.h: No such file or directory` |
| 2 | `expected identifier before ‘const’` |
| 2 | `sys/utsname.h: No such file or directory` |
| 1 | `too many arguments to function ‘int mkdir(const char*)’` |
| 1 | `‘mmap’ was not declared in this scope` |
| 1 | `no matching function for call to ‘ReadFullyGeneric<unix_file::pread>(int&, void*&, size_t&, size_t&)’` |
| 1 | `‘int32_t’ does not name a type` |
| 1 | `sys/syscall.h: No such file or directory` |
| 1 | `asm_defines.h: No such file or directory` |
| 1 | `elf.h: No such file or directory` |
| 1 | `sys/wait.h: No such file or directory` |
| 1 | `expected unqualified-id before numeric constant` |
| 1 | `sys/statvfs.h: No such file or directory` |
| 1 | `lz4.h: No such file or directory` |
| 1 | `sys/socket.h: No such file or directory` |
| 1 | `arpa/inet.h: No such file or directory` |
| 1 | `unicode/utf16.h: No such file or directory` |
| 1 | `sys/mount.h: No such file or directory` |
| 1 | `‘pthread_t’ does not name a type; did you mean ‘_threadid’?` |

## Interpretation

- The `pid_t` and `java.lang.Class.clinitThreadId` assertions are highly repeated ABI/layout symptoms; they should be investigated together, without disabling either assertion.
- The `File and symbols only for use within libart` guards indicate translation units were not consistently compiled with the owning ART target context. Actual compiler commands must be captured from ART build tooling.
- Missing Linux headers and POSIX functions are separate platform-porting work. Empty headers or no-op stubs would risk incorrect runtime behavior.
- This summary groups diagnostics; it does not claim any of the Windows ART failures are resolved.
