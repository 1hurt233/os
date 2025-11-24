/* syscall.h */
#ifndef __SYSCALL_H__
#define __SYSCALL_H__

long sys_write(long fd, const void *buf, long len);
void sys_exit(int code);
void sys_yield(void);
#endif
