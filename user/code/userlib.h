#ifndef __USERLIB_H__
#define __USERLIB_H__

#include <stddef.h>
#include <stdint.h>
#include "syscall.h"

/*=========  文件/终端 相关 ===========*/

/* open flags，与内核保持一致 */
#define O_RDONLY  0
#define O_WRONLY  (1 << 0)
#define O_RDWR    (1 << 1)
#define O_CREATE  0x40       /* Linux O_CREAT */
#define O_TRUNC   0x200      /* Linux O_TRUNC */
#define O_DIRECTORY 0x10000  /* Linux O_DIRECTORY */

#define AT_FDCWD (-100)

/* 写文件/终端：fd=1 表示 stdout */
long write(long fd, const void *buf, size_t len);
long read(long fd, void *buf, size_t len);

/* 打开/关闭文件 */
int  open(const char *path, int flags);
int  close(int fd);
int  mkdir(const char *path, int mode);

/* 退出应用程序：此函数不会返回 */
__attribute__((noreturn))
void exit(int code);

/* 主动放弃 CPU */
void yield(void);

int getpid(void);
int fork(void);
int exec(const char *path);
int wait(int *code);
int waitpid(int pid, int *code);

// 辅助函数
int getchar();
void putchar(char c);
long puts(const char *s);
void print(const char *s);
void print_int(int x);

#endif  /* __USERLIB_H__ */
