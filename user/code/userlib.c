/* user/userlib.c */
#include <stddef.h>
#include "userlib.h"

long write(long fd, const void *buf, size_t len)
{
    return sys_write(fd, buf, (long)len);
}

long read(long fd, void *buf, size_t len)
{
    return sys_read(fd, buf, (long)len);
}

int open(const char *path, int flags)
{
    long fd = sys_open(path, flags);
    if (fd < 0) {
        return -1;
    }
    return (int)fd;
}

int close(int fd)
{
    long ret = sys_close(fd);
    if (ret < 0) {
        return -1;
    }
    return 0;
}

int mkdir(const char *path, int mode)
{
    long ret = sys_mkdir(path, mode);
    if (ret < 0) {
        return -1;
    }
    return 0;
}

__attribute__((noreturn))
void exit(int code)
{
    sys_exit(code);
}

void yield(void)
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

int getpid(void) {
    return (int)sys_getpid();
}

int fork(void)
{
    return (int)sys_fork();
}

int exec(const char *path) {
    return (int)sys_exec(path);
}

int wait(int *code)
{
    while (1) {
        int ret = (int)sys_waitpid(-1, code);
        if (ret == -2) {
            yield();
        } else {
            return ret;
        }
    }
}

int waitpid(int pid, int *code)
{
    while (1) {
        int ret = (int)sys_waitpid(pid, code);
        if (ret == -2) {
            yield();
        } else {
            return ret;
        }
    }
}

int getchar()
{
    char c;
    long n = read(0, &c, 1);
    if (n == 1) {
        return (unsigned char)c;
    }
    return -1;
}

void putchar(char c)
{
    write(1, &c, 1);
}

void print(const char *s)
{
    puts(s);
}

void print_int(int x)
{
    char buf[32];
    int i = 0;
    if (x == 0) {
        putchar('0');
        return;
    }
    if (x < 0) {
        putchar('-');
        x = -x;
    }
    while (x > 0 && i < (int)sizeof(buf)) {
        buf[i++] = (char)('0' + (x % 10));
        x /= 10;
    }
    while (i > 0) {
        i--;
        putchar(buf[i]);
    }
}
