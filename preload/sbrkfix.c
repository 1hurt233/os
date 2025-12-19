#include <stdint.h>

extern int *__errno_location(void);

static inline long __syscall1(long n, long a0_in)
{
    register long a0 asm("a0") = a0_in;
    register long a7 asm("a7") = n;
    asm volatile("ecall" : "+r"(a0) : "r"(a7) : "memory");
    return a0;
}

// Linux riscv64
#define SYS_brk 214

// Linux errno
#define ENOMEM 12

int brk(void *addr)
{
    uintptr_t req = (uintptr_t)addr;
    uintptr_t got = (uintptr_t)__syscall1(SYS_brk, (long)req);
    if (got != req) {
        int *ep = __errno_location();
        if (ep) *ep = ENOMEM;
        return -1;
    }
    return 0;
}

void *sbrk(intptr_t inc)
{
    uintptr_t cur = (uintptr_t)__syscall1(SYS_brk, 0);
    if (inc == 0) {
        return (void *)cur;
    }

    uintptr_t req = (uintptr_t)((intptr_t)cur + inc);
    uintptr_t got = (uintptr_t)__syscall1(SYS_brk, (long)req);
    if (got != req) {
        int *ep = __errno_location();
        if (ep) *ep = ENOMEM;
        return (void *)-1;
    }
    return (void *)cur;
}

