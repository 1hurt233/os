/* user/syscall.c */
#include <stdint.h>
#include "syscall.h"

static inline long syscall2(long id, long arg0, long arg1)
{
    register long a0 asm("a0") = arg0;
    register long a1 asm("a1") = arg1;
    register long a7 asm("a7") = id;

    asm volatile(
        "ecall"
        : "+r"(a0)
        : "r"(a1), "r"(a7)
        : "memory"
    );

    return a0;
}

static inline long syscall3(long id, long arg0, long arg1, long arg2)
{
    register long a0 asm("a0") = arg0;
    register long a1 asm("a1") = arg1;
    register long a2 asm("a2") = arg2;
    register long a7 asm("a7") = id;

    asm volatile (
        "ecall"
        : "+r"(a0)              /* a0 既作输入又作输出 -> 返回值 */
        : "r"(a1), "r"(a2), "r"(a7)
        : "memory"
    );

    return a0;                  /* 系统调用返回值放在 a0 */
}


/* user/syscall.c 继续 */

enum {
    SYSCALL_WRITE = 64,
    SYSCALL_EXIT  = 93,
    SYSCALL_YIELD = 124,
    SYSCALL_GETTIME = 169,
};

long sys_write(long fd, const void *buf, long len)
{
    return syscall3(SYSCALL_WRITE,
                    fd,
                    (long)buf,
                    len);
}


void sys_exit(int xstate)
{
    (void) syscall3(SYSCALL_EXIT, xstate, 0, 0);

}

void sys_yield(void) {
    register long a7 asm("a7") = SYSCALL_YIELD;
    asm volatile("ecall" : : "r"(a7) : "memory");
}

long sys_get_time(TimeVal *tv, long tz)
{
    return syscall2(SYSCALL_GETTIME, (long)tv, tz);
}