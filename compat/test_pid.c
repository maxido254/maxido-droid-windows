#include <sys/types.h>
#include <stdint.h>
#include <unistd.h>

_Static_assert(sizeof(pid_t) == sizeof(int32_t), "ART pid_t must be 32-bit on Windows");
_Static_assert(sizeof(_pid_t) == sizeof(int32_t), "CRT _pid_t bridge must be 32-bit");

int main(void) {
    pid_t process_id = getpid();
    return process_id <= 0;
}
