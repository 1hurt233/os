/* user/userlib.c */
#include <stddef.h>
#include "userlib.h"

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

long get_time(TimeVal *tv)
{
    return sys_get_time(tv, 0);
}

long puts(const char *s)
{
    const char *p = s;
    while (*p) p++;
    return write(1, s, p - s);
}