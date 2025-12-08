#ifndef __USERLIB_H__
#define __USERLIB_H__

#include <stddef.h>
#include <stdint.h>
#include "syscall.h"

/*=========  系统调用封装（对外接口） ===========*/

/* 写文件/终端：fd=1 表示 stdout */
long write(long fd, const void *buf, size_t len);

/* 退出应用程序：此函数不会返回 */
__attribute__((noreturn))
void exit(int code);


long puts(const char *s);
long get_time(TimeVal *tv);
void yield(void);



#endif  /* __USERLIB_H__ */
