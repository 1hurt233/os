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
    SYSCALL_OPEN    = 56,
    SYSCALL_CLOSE   = 57,
    SYSCALL_READ    = 63,

    SYSCALL_WRITE   = 64,
    SYSCALL_EXIT    = 93,
    SYSCALL_YIELD   = 124,
    SYSCALL_GETTIME = 169,
    SYSCALL_GETPID  = 172,
    SYSCALL_FORK    = 220,
    SYSCALL_EXEC    = 221,
    SYSCALL_WAITPID = 260,
};

long sys_read(long fd, void *buf, long len)
{
    return syscall3(SYSCALL_READ, fd, (long)buf, len);
}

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
    while(1);
}

void sys_yield(void) {
    (void) syscall3(SYSCALL_YIELD, 0, 0, 0);
}

long sys_get_time(TimeVal *tv, long tz)
{
    return syscall2(SYSCALL_GETTIME, (long)tv, tz);
}

long sys_getpid(void)
{
    return syscall3(SYSCALL_GETPID, 0, 0, 0);
}

long sys_fork(void)
{
    return syscall3(SYSCALL_FORK, 0, 0, 0);
}

long sys_exec(const char *path)
{
    return syscall3(SYSCALL_EXEC, (long)path, 0, 0);
}

long sys_waitpid(long pid, int *exit_code)
{
    return syscall3(SYSCALL_WAITPID, pid, (long)exit_code, 0);
}

long sys_open(const char *path, uint32_t flags)
{
    return syscall2(SYSCALL_OPEN, (long)path, (long)flags);
}

long sys_close(long fd)
{
    return syscall2(SYSCALL_CLOSE, fd, 0);
}
