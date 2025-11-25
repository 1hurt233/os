// kernel/trap.c
#include "trap.h"
#include "csr.h"
#include "sbi.h"
#include "app.h"
#include "task.h"
#include "timer.h" 

extern void __alltraps(void); //从汇编导入__alltraps地址
extern void __restore(void);

enum {
    SYSCALL_WRITE = 64,
    SYSCALL_EXIT  = 93,
    SYSCALL_YIELD = 124,
};

void trap_init(void)
{
    // stvec 设置为 __alltraps 的地址（direct 模式） stvec  控制 Trap 处理代码的入口地址
    w_stvec((uint64_t)__alltraps);

    // 内核栈指针已经在 entry.S 里设置好了，这里可以先把 sscratch 置 0
    w_sscratch(0);

    k_puts("[trap] stvec set\n");


     // 打开 S 模式访问 U 页的权限（SUM 位，bit 18）
    uint64_t sstatus = r_sstatus();
    sstatus |= (1UL << 18);   // SUM = 1
    w_sstatus(sstatus);
}


void enable_timer_interrupt(void)
{
    uint64_t sie = r_sie();
    // STIE = bit 5
    sie |= (1UL << 5);
    w_sie(sie);
}



void trap_handler(TrapContext *cx)
{
    uint64_t scause = r_scause(); //scause 描述 Trap 的原因
    uint64_t stval  = r_stval();  //stval  给出 Trap 附加信息
    uint64_t sepc   = cx->sepc;
    uint64_t cause_code = scause & ((1ULL << 63) - 1);
    int is_interrupt = (scause >> 63) != 0;


        // 1. S 模式时钟中断：中断 = 1, code = 5
    if (is_interrupt && cause_code == 5) {
        // 每次中断都设定下一次时间
        set_next_trigger();

        // 抢占当前任务，切换到下一个 READY 任务
        task_yield_current(cx);

        // 注意：task_yield_current 内部会 __switch 到下一个任务，
        // 然后通过 __restore 直接回到用户态，不会再回到这里。
        return;
    }

    if (!is_interrupt && cause_code == 8) {  // 8: Env call from U-mode
        // 下一条指令
        cx->sepc += 4;

        uint64_t syscall_id = cx->x[17];     // a7

        if (syscall_id == SYSCALL_WRITE) {
            uint64_t fd   = cx->x[10];       // a0
            uint64_t buf  = cx->x[11];       // a1
            uint64_t len  = cx->x[12];       // a2
            
            if (fd == 1) {   // stdout
                const char *p = (const char *)buf;
                for (uint64_t i = 0; i < len; i++) {
                    sbi_console_putchar(p[i]);
                }
            }
            cx->x[10] = len; // 返回值放 a0

        } else if (syscall_id == SYSCALL_EXIT) {

            uint64_t code = cx->x[10];       // a0
            (void)code;
            k_puts("[kernel] sys_exit -> task_exit_current\n");
            task_exit_current(cx);

        } else if (syscall_id == SYSCALL_YIELD) {

            k_puts("[kernel] sys_yield -> task_yield_current\n");
            task_yield_current(cx);
            // 调度完之后，当前任务被切回来，返回它的 TrapContext

        } else {
            // 未实现的 syscall
        k_puts("TRAP scause=");
        k_puthex(scause);
        k_puts(" stval=");
        k_puthex(stval);
        k_puts(" sepc=");
        k_puthex(sepc);
        k_putc('\n');
            k_puts("unknown syscall");
            while (1) {}
        }
    } else {
        // 其他 trap，先简单打印然后死循环
        k_puts("TRAP scause=");
        k_puthex(scause);
        k_puts(" stval=");
        k_puthex(stval);
        k_puts(" sepc=");
        k_puthex(sepc);
        k_putc('\n');
        k_puts("else TRAP");
        while (1) {}

    }
}
