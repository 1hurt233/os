
// kernel/main.c
#include "sbi.h"
#include "batch.h"
#include "trap.h"



void os_main(void)
{

    trap_init();  // 设置trap的入口地址为trap.S里的__alltraps
    batch_init(); // 读取批处理系统的用户程序的地址
    batch_run_next_app(); //开始执行用户程序

    while (1) { }
}
