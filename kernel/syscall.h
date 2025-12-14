#pragma once
#include <stdint.h>
#include "mmu.h"

// 内核侧 syscall 编号
enum {
    SYSCALL_GETCWD    = 17,
    SYSCALL_DUP       = 23,
    SYSCALL_DUP3      = 24,
    SYSCALL_MKDIRAT   = 34,
    SYSCALL_UNLINKAT  = 35,
    SYSCALL_UMOUNT2   = 39,
    SYSCALL_MOUNT     = 40,
    SYSCALL_CHDIR     = 49,
    SYSCALL_OPENAT    = 56,
    SYSCALL_CLOSE     = 57,
    SYSCALL_PIPE2     = 59,
    SYSCALL_GETDENTS  = 61,
    SYSCALL_READ      = 63,
    SYSCALL_WRITE     = 64,
    SYSCALL_EXIT      = 93,
    SYSCALL_NANOSLEEP = 101,
    SYSCALL_YIELD     = 124,
    SYSCALL_TIMES     = 153,
    SYSCALL_UNAME     = 160,
    SYSCALL_GETTIME   = 169,
    SYSCALL_GETPID    = 172,
    SYSCALL_GETPPID   = 173,
    SYSCALL_BRK       = 214,
    SYSCALL_FSTAT     = 80,
    SYSCALL_MUNMAP    = 215,
    SYSCALL_CLONE     = 220,
    SYSCALL_EXEC      = 221,
    SYSCALL_MMAP      = 222,
    SYSCALL_WAITPID   = 260,
};

// openat 的特殊 dirfd：表示“当前工作目录”
#define AT_FDCWD (-100)

typedef struct {
    uint64_t sec;
    uint64_t usec;
} TimeVal;

#include "trap.h"

uint64_t sys_write(uint64_t fd, uint64_t buf, uint64_t len);
int64_t  sys_read(uint64_t fd, uint64_t buf, uint64_t len);
int64_t  sys_get_time(uint64_t ts_u, uint64_t tz);
int64_t  sys_getpid(void);
int64_t  sys_getppid(void);
int64_t  sys_fork(TrapContext *cx);
int64_t  sys_clone(uint64_t flags, uint64_t stack, uint64_t ptid,
                   uint64_t tls, uint64_t ctid, TrapContext *cx);
int64_t  sys_exec(TrapContext *cx, uint64_t path_u);
int64_t  sys_waitpid(int pid, uint64_t exit_code_u);
int64_t  sys_openat(int64_t dirfd, uint64_t path_u, uint64_t flags, uint64_t mode);
int64_t  sys_close(uint64_t fd);
int64_t  sys_uname(uint64_t buf_u);
int64_t  sys_times(uint64_t tms_u);
int64_t  sys_dup(int oldfd);
int64_t  sys_dup3(int oldfd, int newfd, int flags);
uint64_t sys_brk(uint64_t addr_u);
uint64_t sys_getcwd(uint64_t buf_u, uint64_t size);
int64_t  sys_chdir(uint64_t path_u);
int64_t  sys_mkdirat(int64_t dirfd, uint64_t path_u, uint64_t mode);
int64_t  sys_nanosleep(uint64_t req_u, uint64_t rem_u);
int64_t  sys_mount(uint64_t dev_u, uint64_t dir_u, uint64_t fstype_u,
                   uint64_t flags, uint64_t data_u);
int64_t  sys_umount2(uint64_t dir_u, uint64_t flags);
int64_t  sys_unlinkat(int64_t dirfd, uint64_t path_u, uint64_t flags);
int64_t  sys_fstat(int fd, uint64_t stat_u);
uint64_t sys_mmap(uint64_t addr, uint64_t len, uint64_t prot,
                  uint64_t flags, uint64_t fd, uint64_t offset);
int64_t  sys_munmap(uint64_t addr, uint64_t len);
int64_t  sys_getdents64(int fd, uint64_t dirp_u, uint64_t len);
int64_t  sys_pipe2(uint64_t fds_u, uint64_t flags);
int64_t  sys_clone(uint64_t flags, uint64_t stack, uint64_t ptid,
                   uint64_t tls, uint64_t ctid, TrapContext *cx);
