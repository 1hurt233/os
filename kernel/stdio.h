// kernel/stdio.h
#pragma once
#include <stdarg.h>
#include <stddef.h>

int printf(const char *format, ...);
int snprintf(char *str, size_t size, const char *format, ...); // lwext4 might use it

