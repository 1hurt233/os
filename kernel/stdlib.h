// kernel/stdlib.h
#pragma once
#include <stddef.h>

void *ext4_user_malloc(size_t size);
void *ext4_user_calloc(size_t n, size_t size);
void ext4_user_free(void *addr);
