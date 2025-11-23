#ifndef __USERLIB_H__
#define __USERLIB_H__

#include <stddef.h>

/*=========  系统调用封装（对外接口） ===========*/

/* 写文件/终端：fd=1 表示 stdout */
long write(long fd, const void *buf, size_t len);

/* 退出应用程序：此函数不会返回 */
__attribute__((noreturn))
void exit(int code);

/*=========  简易输出接口  ===========*/

/* 直接输出 '\0' 结尾字符串到 stdout */
long puts(const char *s);

/*
 * 打印一行（自动添加 '\n'）
 * 可选：如果你想简化 "println!" 也可以加一个：
 *
 * long println(const char *s);
 */

#endif  /* __USERLIB_H__ */
