
// kernel/main.c
#include "sbi.h"
#include "app.h"
#include "trap.h"
#include "task.h"
#include "timer.h"
#include "mmu.h"

void os_main(void)
{

    // 1. trap 入口
    trap_init();

    // 2. 多道程序加载
    app_load_all();

    // 3. 初始化任务管理器（为每个 app 建立 Task / TrapContext / TaskContext）
    task_init();

    // 4. 构建内核页表并启用 Sv39（恒等映射 0x8020_0000..0x8100_0000）
    PageTable kpt;
    kernel_pagetable_init(&kpt);
    mmu_enable(&kpt);

    // 3.5 开启时钟中断 + 设置第一次触发时间
    enable_timer_interrupt();
    set_next_trigger();

    // 4. 启动第一个任务
    task_run_first();

    while (1) { }
}
