/* Step 9: the parts of Linux <sys/mman.h> that ART needs, built on Windows memory calls.
 * Limits: no shared file mappings, and MAP_FIXED only works inside memory already reserved. */
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef NOGDI
#define NOGDI
#endif
#include <windows.h>
#include <errno.h>
#include <io.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_SHARED 0x01
#define MAP_PRIVATE 0x02
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_ANON MAP_ANONYMOUS
#define MAP_FAILED ((void*)-1)
#define MADV_NORMAL 0
#define MADV_WILLNEED 3
#define MADV_DONTNEED 4
#define MS_ASYNC 1
#define MS_SYNC 4

static inline DWORD compat_protect(int prot) {
  if (prot & PROT_EXEC) return (prot & PROT_WRITE) ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ;
  if (prot & PROT_WRITE) return PAGE_READWRITE;
  return (prot & PROT_READ) ? PAGE_READONLY : PAGE_NOACCESS;
}

static inline void* mmap(void* addr, size_t len, int prot, int flags, int fd, long long offset) {
  if (len == 0 || ((flags & MAP_SHARED) && !(flags & MAP_ANONYMOUS))) { errno = EINVAL; return MAP_FAILED; }
  void* p = NULL;
  if (flags & MAP_FIXED) {
    p = VirtualAlloc(addr, len, MEM_COMMIT, PAGE_READWRITE);
    if (p) memset(p, 0, len);
  } else {
    if (addr) p = VirtualAlloc(addr, len, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!p) p = VirtualAlloc(NULL, len, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  }
  if (!p) { errno = ENOMEM; return MAP_FAILED; }
  if (!(flags & MAP_ANONYMOUS)) {  /* private file mapping: copy the file's bytes in */
    long long old = _lseeki64(fd, 0, SEEK_CUR);
    size_t done = 0;
    if (_lseeki64(fd, offset, SEEK_SET) < 0) { errno = EBADF; goto fail; }
    while (done < len) {
      unsigned chunk = len - done > 0x40000000u ? 0x40000000u : (unsigned)(len - done);
      int n = _read(fd, (char*)p + done, chunk);
      if (n < 0) { errno = EIO; goto fail; }
      if (n == 0) break;
      done += (size_t)n;
    }
    _lseeki64(fd, old, SEEK_SET);
  }
  {
    DWORD previous;
    if (!VirtualProtect(p, len, compat_protect(prot), &previous)) { errno = EACCES; goto fail; }
  }
  return p;
fail:
  if (!(flags & MAP_FIXED)) VirtualFree(p, 0, MEM_RELEASE);
  return MAP_FAILED;
}

static inline int munmap(void* addr, size_t len) {
  MEMORY_BASIC_INFORMATION info, next;
  if (!VirtualQuery(addr, &info, sizeof info)) { errno = EINVAL; return -1; }
  /* Release only when the request covers the whole allocation; otherwise just free the pages. */
  if (info.AllocationBase == addr) {
    char* end = (char*)addr;
    while (VirtualQuery(end, &next, sizeof next) && next.AllocationBase == addr) end += next.RegionSize;
    if ((size_t)(end - (char*)addr) <= ((len + 4095) & ~(size_t)4095))
      return VirtualFree(addr, 0, MEM_RELEASE) ? 0 : -1;
  }
  return VirtualFree(addr, len, MEM_DECOMMIT) ? 0 : -1;
}

static inline int mprotect(void* addr, size_t len, int prot) {
  DWORD previous;
  if (VirtualProtect(addr, len, compat_protect(prot), &previous)) return 0;
  errno = EACCES;
  return -1;
}

/* DONTNEED must leave anonymous pages reading as zero, as on Linux. */
static inline int madvise(void* addr, size_t len, int advice) {
  if (advice != MADV_DONTNEED) return 0;
  char* p = (char*)addr;
  char* end = p + len;
  while (p < end) {
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery(p, &info, sizeof info)) { errno = EINVAL; return -1; }
    size_t n = (size_t)((char*)info.BaseAddress + info.RegionSize - p);
    if (n > (size_t)(end - p)) n = (size_t)(end - p);
    if (info.State == MEM_COMMIT) {
      if (!VirtualFree(p, n, MEM_DECOMMIT) || !VirtualAlloc(p, n, MEM_COMMIT, info.Protect)) { errno = ENOMEM; return -1; }
    }
    p += n;
  }
  return 0;
}

static inline int msync(void* addr, size_t len, int flags) { (void)addr; (void)len; (void)flags; return 0; }
