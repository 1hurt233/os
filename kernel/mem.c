// kernel/string.c
#include <stddef.h>

void *memset(void *s, int c, size_t n) {
    unsigned char *p = (unsigned char *)s;
    unsigned char v = (unsigned char)c;
    while (n--) {
        *p++ = v;
    }
    return s;
}

void *memcpy(void *dest, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s2 = (const unsigned char *)src;
    while (n--) {
        *d++ = *s2++;
    }
    return dest;
}


// 为防止类似 xxx ={0};被编译器编译成memset又没有libc库的问题