// kernel/trap.h
#ifndef __TRAP_H__
#define __TRAP_H__

#include <stdint.h>

#define PAGE_SIZE       0x1000UL

// trampoline 在最高一页，trap context 在倒数第二页
#define TRAMPOLINE      (0xFFFFFFFFFFFFF000ULL)
#define TRAP_CONTEXT    (0xFFFFFFFFFFFFE000ULL)

typedef struct TrapContext {
    uint64_t x[32];     // x0..x31
    uint64_t sstatus;   //sstatus 的 SPP 字段会被修改为 CPU 当前的特权级（U/S）
    uint64_t sepc;      //sepc 会被修改为 Trap 处理完成后默认会执行的下一条指令的地址

    uint64_t kernel_satp;   
    uint64_t trap_handler;  // 新增：内核 trap_handler 函数指针
    uint64_t kernel_sp;      // 这个 task 的内核栈顶 VA
} TrapContext; 

//陷入trap时保存环境的结构体

void trap_init(void);
void trap_handler(void);

// 新增：开启 S 模式时钟中断
void enable_timer_interrupt(void);
void trap_return(void);
#endif
