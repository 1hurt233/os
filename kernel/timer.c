// kernel/timer.c
#include "timer.h"
#include "csr.h"
#include "sbi.h"

uint64_t get_time(void)
{
    return r_time();
}

void set_next_trigger(void)
{
    uint64_t now = get_time();
    uint64_t interval = CLOCK_FREQ / TICKS_PER_SEC;  // 约 10ms
    sbi_set_timer(now + interval);
}
