/* A paired aligned-allocation adapter for ART code ported to Win32.
 *
 * IMPORTANT: allocations returned here must be released with
 * art_aligned_free(), never free(). Windows CRT aligned allocations use a
 * distinct allocator/deallocator pair.
 */
#pragma once

#include <errno.h>
#include <stddef.h>

#if defined(_WIN32)
#include <malloc.h>

static inline int art_posix_memalign(void **memptr, size_t alignment, size_t size) {
    if (memptr == NULL || alignment < sizeof(void *) ||
        (alignment & (alignment - 1)) != 0 || alignment % sizeof(void *) != 0) {
        return EINVAL;
    }

    void *result = _aligned_malloc(size, alignment);
    if (result == NULL) {
        return ENOMEM;
    }
    *memptr = result;
    return 0;
}

static inline void art_aligned_free(void *ptr) {
    _aligned_free(ptr);
}
#else
#include <stdlib.h>

static inline int art_posix_memalign(void **memptr, size_t alignment, size_t size) {
    return posix_memalign(memptr, alignment, size);
}

static inline void art_aligned_free(void *ptr) {
    free(ptr);
}
#endif
