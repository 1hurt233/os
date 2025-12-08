// kernel/timer.h
#pragma once
#include <stdint.h>

#define CLOCK_FREQ    12500000UL   // QEMU virt 默认 12.5 MHz
#define TICKS_PER_SEC 100UL        // 每秒 100 次中断 -> 10ms 一个 tick

uint64_t get_time(void);
uint64_t get_time_us(void);
void set_next_trigger(void);
