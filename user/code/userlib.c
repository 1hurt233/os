/* user/userlib.c */
#include <stddef.h>
#include "syscall.h"   /* 自己写个头文件声明上面的 sys_* */

long write(long fd, const void *buf, size_t len)
{
    return sys_write(fd, buf, (long)len);
}

__attribute__((noreturn))
void exit(int code)
{
    sys_exit(code);
}


void yield()
{
    sys_yield();
}



long puts(const char *s)
{
    const char *p = s;
    while (*p) p++;
    return write(1, s, p - s);
}