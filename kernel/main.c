// kernel/main.c
#include "sbi.h"
#include "app.h"
#include "trap.h"
#include "task.h"
#include "timer.h"
#include "mmu.h"
#include "csr.h"
#include "efs.h"

void os_main(void)
{
    trap_init();

    // ---- ext4 + fs 自检（可以保留一个选项开关）----
    efs_init_ramfs();
    // efs_list_root();
    // test_read_one_script();  // 自检好了之后，可以注释掉或放到调试开关里

    // ---- 正式启动路径：恢复你原来注释掉的这段 ----
    // 2. 多道程序加载（如果你现在不靠 easy-fs 就可以改写这部分）
    app_load_all();   // 这个按你后面打通 ext4 再讨论要不要

    // 3. 内核页表 + Sv39
    PageTable kpt;
    kernel_pagetable_init(&kpt);
    mmu_enable(&kpt);

    task_init(&kpt);

    // 使用 TRAMPOLINE 作为 trap 入口
    w_stvec(TRAMPOLINE);

    enable_timer_interrupt();
    set_next_trigger();

    task_run_first();     // 不再返回

    while (1) { }
}
