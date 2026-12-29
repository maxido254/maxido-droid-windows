/* ART's POSIX ABI types for a 64-bit Windows host.
 *
 * Windows process IDs are 32-bit, and ART stores pid_t in 32-bit runtime
 * fields. MinGW-w64 has historically exposed a 64-bit pid_t on Win64 in both
 * sys/types.h and winpthreads' pthread_compat.h. The build must first run
 * patch_mingw_pid.py against the selected MinGW header tree. This pre-include
 * then protects the CRT sys/types.h declaration; the pthread header's separate
 * declaration is made the same type by that targeted header patch.
 *
 * Windows-native DWORD, HANDLE, uintptr_t and thread handles remain unchanged.
 */
#pragma once

#include <stdint.h>

#if defined(_WIN32) && !defined(_PID_T_)
#define _PID_T_
typedef int32_t _pid_t;
typedef int32_t pid_t;

#include <pthread.h>
#include <stdlib.h>
#include <malloc.h>

#if defined(__cplusplus)
static_assert(sizeof(pid_t) == sizeof(int32_t), "ART requires a 32-bit pid_t");
#else
_Static_assert(sizeof(pid_t) == sizeof(int32_t), "ART requires a 32-bit pid_t");
#endif
#endif
