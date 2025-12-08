// kernel/timer.c
#include "timer.h"
#include "csr.h"
#include "sbi.h"

uint64_t get_time(void)
{
    return r_time();
}

uint64_t get_time_us(void)
{
    // 避免引入 128 位除法 (__udivti3) 依赖，采用分解计算：
    // ticks = 高秒部分 + 余数部分
    // us = (ticks / CLOCK_FREQ) * 1_000_000
    //    + (ticks % CLOCK_FREQ) * 1_000_000 / CLOCK_FREQ
    uint64_t ticks = get_time();
    uint64_t sec   = ticks / CLOCK_FREQ;
    uint64_t rem   = ticks % CLOCK_FREQ;
    uint64_t us    = sec * 1000000ULL;
    us += (rem * 1000000ULL) / CLOCK_FREQ;
    return us;
}

void set_next_trigger(void)
{
    uint64_t now = get_time();
    uint64_t interval = CLOCK_FREQ / TICKS_PER_SEC;  // 约 10ms
    sbi_set_timer(now + interval);
}
