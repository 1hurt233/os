// kernel/trap.h
#ifndef __TRAP_H__
#define __TRAP_H__

#include <stdint.h>

typedef struct TrapContext {
    uint64_t x[32];     // x0..x31
    uint64_t sstatus;   //sstatus 的 SPP 字段会被修改为 CPU 当前的特权级（U/S）
    uint64_t sepc;      //sepc 会被修改为 Trap 处理完成后默认会执行的下一条指令的地址
} TrapContext; 

//陷入trap时保存环境的结构体

void trap_init(void);
void trap_handler(TrapContext *cx);

// 新增：开启 S 模式时钟中断
void enable_timer_interrupt(void);

#endif
