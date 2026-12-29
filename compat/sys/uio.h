#pragma once
#include <io.h>
#include <stddef.h>
#include <sys/types.h>
struct iovec { void* iov_base; size_t iov_len; };
static inline long long readv(int fd, const struct iovec* v, int count) {
  long long total = 0;
  for (int i = 0; i < count; i++) {
    int n = _read(fd, v[i].iov_base, (unsigned)v[i].iov_len);
    if (n < 0) return total ? total : -1;
    total += n;
    if ((size_t)n < v[i].iov_len) break;
  }
  return total;
}
static inline long long writev(int fd, const struct iovec* v, int count) {
  long long total = 0;
  for (int i = 0; i < count; i++) {
    int n = _write(fd, v[i].iov_base, (unsigned)v[i].iov_len);
    if (n < 0) return total ? total : -1;
    total += n;
    if ((size_t)n < v[i].iov_len) break;
  }
  return total;
}
