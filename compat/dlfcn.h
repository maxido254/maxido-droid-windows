/* Loads Windows DLLs only. Android .so files need a separate ELF loader. */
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
#define RTLD_LAZY 1
#define RTLD_NOW 2
#define RTLD_GLOBAL 0x100
#define RTLD_LOCAL 0
#define RTLD_NOLOAD 4
#define RTLD_NODELETE 0x1000
#define RTLD_DEFAULT ((void*)0)
static inline void* dlopen(const char* name, int flags) {
  HMODULE m = NULL;
  if (!name) return (void*)GetModuleHandleA(NULL);
  if (flags & RTLD_NOLOAD) return GetModuleHandleExA(0, name, &m) ? (void*)m : NULL;
  return (void*)LoadLibraryA(name);
}
static inline void* dlsym(void* h, const char* name) {
  return (void*)GetProcAddress(h ? (HMODULE)h : GetModuleHandleA(NULL), name);
}
static inline int dlclose(void* h) { return FreeLibrary((HMODULE)h) ? 0 : -1; }
static inline const char* dlerror(void) { return GetLastError() ? "Windows library load error" : NULL; }
