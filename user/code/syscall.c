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

    asm volatile(
        "ecall"
        : "+r"(a0)
        : "r"(a1), "r"(a2), "r"(a7)
        : "memory"
    );
    return a0;
}

static inline long syscall4(long id, long arg0, long arg1, long arg2, long arg3)
{
    register long a0 asm("a0") = arg0;
    register long a1 asm("a1") = arg1;
    register long a2 asm("a2") = arg2;
    register long a3 asm("a3") = arg3;
    register long a7 asm("a7") = id;

    asm volatile(
        "ecall"
        : "+r"(a0)
        : "r"(a1), "r"(a2), "r"(a3), "r"(a7)
        : "memory"
    );
    return a0;
}

enum {
    SYSCALL_MKDIRAT = 34,
    SYSCALL_OPENAT  = 56,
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

long sys_openat(long dirfd, const char *path, int flags, int mode)
{
    return syscall4(SYSCALL_OPENAT, dirfd, (long)path, flags, mode);
}

long sys_open(const char *path, int flags)
{
    return sys_openat(AT_FDCWD, path, flags, 0);
}

long sys_mkdirat(long dirfd, const char *path, int mode)
{
    return syscall3(SYSCALL_MKDIRAT, dirfd, (long)path, mode);
}

long sys_mkdir(const char *path, int mode)
{
    return sys_mkdirat(AT_FDCWD, path, mode);
}

long sys_close(long fd)
{
    return syscall3(SYSCALL_CLOSE, fd, 0, 0);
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
