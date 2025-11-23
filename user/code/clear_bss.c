// kernel/clear_bss.c
#include <stdint.h>

// 这两个符号由链接脚本提供，表示 .bss 段的起始和结束地址
extern uint8_t sbss[];
extern uint8_t ebss[];

void clear_bss(void)
{
    for (uint8_t *p = sbss; p < ebss; p++) {
        *p = 0;
    }
}