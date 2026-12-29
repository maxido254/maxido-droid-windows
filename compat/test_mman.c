#include <stdio.h>
#include <sys/mman.h>
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void) {
  char* p = (char*)mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  CHECK(p != MAP_FAILED);
  p[0] = 7; p[5000] = 9;
  CHECK(mprotect(p, 4096, PROT_READ) == 0);
  CHECK(p[0] == 7);
  CHECK(madvise(p, 65536, MADV_DONTNEED) == 0);
  CHECK(p[0] == 0 && p[5000] == 0);
  CHECK(munmap(p + 32768, 32768) == 0);
  p[5000] = 1;
  CHECK(p[5000] == 1);
  CHECK(munmap(p, 65536) == 0);
  puts("PASS mman");
  return 0;
}
