/* syscall.h */
#ifndef __SYSCALL_H__
#define __SYSCALL_H__

#include <stdint.h>

typedef struct {
    uint64_t sec;
    uint64_t usec;
} TimeVal;

long sys_write(long fd, const void *buf, long len);
long sys_read(long fd, void *buf, long len);
void sys_exit(int code);
void sys_yield(void);
long sys_get_time(TimeVal *tv, long tz);
long sys_getpid(void);
long sys_fork(void);
long sys_exec(const char *path);
long sys_waitpid(long pid, int *exit_code);
long sys_open(const char *path, uint32_t flags);
long sys_close(long fd);

#endif
