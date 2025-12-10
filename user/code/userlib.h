#ifndef __USERLIB_H__
#define __USERLIB_H__

#include <stddef.h>
#include <stdint.h>
#include "syscall.h"

typedef uint32_t OpenFlags;

enum {
    O_RDONLY = 0,
    O_WRONLY = 1u << 0,
    O_RDWR   = 1u << 1,
    O_CREATE = 1u << 9,
    O_TRUNC  = 1u << 10,
};

int open(const char *path, OpenFlags flags);
int close(int fd);

/*=========  系统调用封装（对外接口） ===========*/

/* 写文件/终端：fd=1 表示 stdout */
long write(long fd, const void *buf, size_t len);
long read(long fd, void *buf, size_t len);

/* 退出应用程序：此函数不会返回 */
__attribute__((noreturn))
void exit(int code);


long puts(const char *s);
long get_time(TimeVal *tv);
void yield(void);

int getpid(void);
int fork(void);
int exec(const char *path);
int wait(int *code);
int waitpid(int pid, int *code);

// 辅助函数
int getchar();
void putchar(char c);
void print(const char *s);
void print_int(int x);

#endif  /* __USERLIB_H__ */
