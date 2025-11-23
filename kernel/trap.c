// kernel/trap.c
#include "trap.h"
#include "csr.h"
#include "sbi.h"
#include "batch.h"

extern void __alltraps(void); //从汇编导入__alltraps地址
extern void __restore(void);

/* 简单打印函数复用之前的 */
static void k_putc(char c) { sbi_console_putchar(c); }
static void k_puts(const char *s) { while (*s) k_putc(*s++); }
static void k_puthex(uint64_t x) {
    const char *hex = "0123456789abcdef";
    k_puts("0x");
    for (int i = 60; i >= 0; i -= 4) {
        k_putc(hex[(x >> i) & 0xf]);
    }
}

void trap_init(void)
{
    // stvec 设置为 __alltraps 的地址（direct 模式） stvec  控制 Trap 处理代码的入口地址
    w_stvec((uint64_t)__alltraps);

    // 内核栈指针已经在 entry.S 里设置好了，这里可以先把 sscratch 置 0
    w_sscratch(0);

    k_puts("[trap] stvec set\n");
}



enum {
    SYSCALL_WRITE = 64,
    SYSCALL_EXIT  = 93,
};

TrapContext * trap_handler(TrapContext *cx)
{
    uint64_t scause = r_scause(); //scause 描述 Trap 的原因
    uint64_t stval  = r_stval();  //stval  给出 Trap 附加信息
    uint64_t sepc   = cx->sepc;
        k_puts("TRAP scause=");
        k_puthex(scause);
        k_puts(" stval=");
        k_puthex(stval);
        k_puts(" sepc=");
        k_puthex(sepc);
        k_putc('\n');
    uint64_t cause_code = scause & ((1ULL << 63) - 1);
    int is_interrupt = (scause >> 63) != 0;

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
            return cx;

        } else if (syscall_id == SYSCALL_EXIT) {

            uint64_t code = cx->x[10];       // a0
            (void)code;
            // 直接运行下一个 app
            batch_run_next_app();
            // 理论上不返回
        } else {
            // 未实现的 syscall
            sbi_console_putchar('E');
            sbi_console_putchar('R');
            sbi_console_putchar('R');
            while (1) {}
        }
    } else {
        // 其他 trap，先简单打印然后死循环
        k_puts("else TRAP");
        while (1) {}
        return cx;
    }
}
