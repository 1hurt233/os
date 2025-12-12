// kernel/printf.c
#include "stdio.h"
#include "sbi.h"

static void print_dec(unsigned long n, int sign) {
    if (sign && (long)n < 0) {
        k_puts("-");
        n = -((long)n);
    }
    if (n == 0) {
        k_puts("0");
        return;
    }
    char buf[32];
    int i = 0;
    while (n > 0) {
        buf[i++] = '0' + (n % 10);
        n /= 10;
    }
    while (i > 0) {
        char c = buf[--i];
        char s[2] = {c, 0};
        k_puts(s);
    }
}

static void print_hex(unsigned long n) {
    // k_puthex prints 0x...
    k_puthex(n);
}

int printf(const char *format, ...) {
    va_list ap;
    va_start(ap, format);
    const char *p = format;
    while (*p) {
        if (*p == '%') {
            p++;
            // Skip length modifiers
            while (*p == 'l' || *p == 'z' || *p == 'h') p++;
            
            if (*p == 's') {
                char *s = va_arg(ap, char*);
                if (!s) s = "(null)";
                k_puts(s);
            }
            else if (*p == 'd' || *p == 'i') print_dec(va_arg(ap, int), 1);
            else if (*p == 'u') print_dec(va_arg(ap, unsigned int), 0);
            else if (*p == 'x' || *p == 'X' || *p == 'p') print_hex(va_arg(ap, unsigned long));
            else if (*p == 'c') {
                char c = (char)va_arg(ap, int);
                char s[2] = {c, 0};
                k_puts(s);
            } else {
                k_puts("?");
            }
        } else {
            char s[2] = {*p, 0};
            k_puts(s);
        }
        p++;
    }
    va_end(ap);
    return 0;
}

int snprintf(char *str, size_t size, const char *format, ...) {
    // Dummy
    if (size > 0) str[0] = '\0';
    return 0;
}

