#pragma once
#include <stdint.h>
#include "mmu.h"

// 内核侧 syscall 编号
enum {
    SYSCALL_OPEN      = 56,
    SYSCALL_CLOSE     = 57,
    SYSCALL_READ      = 63,
    SYSCALL_WRITE     = 64,
    SYSCALL_EXIT      = 93,
    SYSCALL_YIELD     = 124,
    SYSCALL_GETTIME   = 169,
    SYSCALL_GETPID    = 172,
    SYSCALL_FORK      = 220,
    SYSCALL_EXEC      = 221,
    SYSCALL_WAITPID   = 260,
};

typedef struct {
    uint64_t sec;
    uint64_t usec;
} TimeVal;

#include "trap.h"

uint64_t sys_write(uint64_t fd, uint64_t buf, uint64_t len);
int64_t  sys_read(uint64_t fd, uint64_t buf, uint64_t len);
int64_t  sys_get_time(uint64_t ts_u, uint64_t tz);
int64_t  sys_getpid(void);
int64_t  sys_fork(TrapContext *cx);
int64_t  sys_exec(TrapContext *cx, uint64_t path_u);
int64_t  sys_waitpid(int pid, uint64_t exit_code_u);
int64_t  sys_open(uint64_t path_u, uint64_t flags, uint64_t mode);
int64_t  sys_close(uint64_t fd);



