
// kernel/main.c
#include "sbi.h"
#include "app.h"
#include "trap.h"
#include "task.h"
#include "timer.h"


void os_main(void)
{

    // 1. trap 入口
    trap_init();

    // 2. 多道程序加载
    app_load_all();

    // 3. 初始化任务管理器（为每个 app 建立 Task / TrapContext / TaskContext）
    task_init();

    // 3.5 开启时钟中断 + 设置第一次触发时间
    enable_timer_interrupt();
    set_next_trigger();

    // 4. 启动第一个任务
    task_run_first();

    while (1) { }
}
