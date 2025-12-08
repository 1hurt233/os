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
    SYSCALL_GETTIME = 169,
};

static int copy_to_user(PageTable *upt,
                        uintptr_t u_dst,
                        const void *k_src,
                        size_t len)
{
    const uint8_t *ks = (const uint8_t *)k_src;
    size_t remain = len;

    while (remain > 0) {
        uintptr_t page_off = u_dst & (PAGE_SIZE - 1);
        size_t chunk = PAGE_SIZE - page_off;
        if (chunk > remain) chunk = remain;

        uintptr_t kva = user_va_to_kva(upt, u_dst);
        if (kva == 0) {
            return -1;  // 用户地址无效/不可写
        }

        uint8_t *dst = (uint8_t *)kva;
        for (size_t i = 0; i < chunk; i++) {
            dst[i] = ks[i];
        }

        ks     += chunk;
        u_dst  += chunk;
        remain -= chunk;
    }
    return 0;
}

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

extern char strampoline[];

void trap_return() {

    uintptr_t user_satp = current_user_token();
    uintptr_t trap_cx_va = TRAP_CONTEXT;      // app 页里的 trap context VA
    // 计算 trampoline 里的 __restore 虚拟地址
    uintptr_t restore_va =  TRAMPOLINE  + (uintptr_t)__restore - (uintptr_t)strampoline;

    // 用裸汇编：
    asm volatile(
        "mv a0, %1\n"      // a0 = trap_cx_va
        "mv a1, %2\n"      // a1 = user_satp
        "fence.i\n"
        "jr %0\n"          // 跳到 trampoline 里的 __restore
        :
        : "r"(restore_va), // %0
          "r"(trap_cx_va), // %1
          "r"(user_satp)   // %2
        : "a0", "a1", "memory"
    );
}

uint64_t sys_write(uint64_t fd, uint64_t buf, uint64_t len)
{
    if (fd != 1) {
        // 只支持 stdout
        return -1;
    }

    PageTable *upt = current_user_pagetable();
    if (upt == NULL) {
        return -1;
    }

    uintptr_t uva    = (uintptr_t)buf;  // 用户虚拟地址
    uint64_t  remain = len;
    uint64_t   written = 0;

    while (remain > 0) {
        // 当前 uva 在页内的偏移
        uintptr_t page_off = uva & (PAGE_SIZE - 1);
        uintptr_t chunk = PAGE_SIZE - page_off;
        if (chunk > remain) {
            chunk = remain;
        }

        // 把这一页的起始地址翻译成 kernel VA
        uintptr_t kva = user_va_to_kva(upt, uva);
        if (kva == 0) {
            // 用户传了坏指针
            break;
        }

        char *p = (char *)kva;

        // 打印这一段
        for (uintptr_t i = 0; i < chunk; i++) {
            sbi_console_putchar(p[i]);
        }

        uva    += chunk;
        remain -= chunk;
        written += chunk;
    }

    return written;   // 和 Linux 一样，返回实际写入长度
}


typedef struct {
    uint64_t sec;
    uint64_t usec;
} TimeVal;
int64_t sys_get_time(uint64_t ts_u, uint64_t tz)
{
    (void)tz;

    PageTable *upt = current_user_pagetable();
    if (!upt) {
        return -1;
    }

    // 计算当前时间（这里假设有 get_time_us）
    uint64_t usec_total = get_time_us();   // 或者先 ms 再换算
    TimeVal tv;
    tv.sec  = usec_total / 1000000ull;
    tv.usec = usec_total % 1000000ull;

    // 把 tv 拷贝到用户空间 ts 指针位置
    if (copy_to_user(upt, ts_u, &tv, sizeof(TimeVal)) < 0) {
        return -1;
    }
    return 0;
}



void trap_handler(void)
{

    TrapContext *cx = task_current_trap_cx(); 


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
        task_yield_current();

        // 注意：task_yield_current 内部会 __switch 到下一个任务，
        // 然后通过 __restore 直接回到用户态，不会再回到这里。
    }else if (!is_interrupt && cause_code == 8) {  // 8: Env call from U-mode
        // 下一条指令
        cx->sepc += 4;

        uint64_t syscall_id = cx->x[17];     // a7

        if (syscall_id == SYSCALL_WRITE) {
            uint64_t fd   = cx->x[10];       // a0
            uint64_t buf  = cx->x[11];       // a1
            uint64_t len  = cx->x[12];       // a2
            uint64_t ret = sys_write(fd , buf ,len);
            cx->x[10] = ret; // 返回值放 a0

        } else if (syscall_id == SYSCALL_EXIT) {

            uint64_t code = cx->x[10];       // a0
            (void)code;
            k_puts("[kernel] sys_exit -> task_exit_current\n");
            task_exit_current(cx);

        } else if (syscall_id == SYSCALL_YIELD) {

            k_puts("[kernel] sys_yield -> task_yield_current\n");
            task_yield_current(cx);
            // 调度完之后，当前任务被切回来，返回它的 TrapContext

        } else if (syscall_id == SYSCALL_GETTIME) {
            uint64_t ts_u = cx->x[10];   // a0 -> struct TimeVal*
            uint64_t tz   = cx->x[11];   // a1 -> 未使用
            int64_t ret = sys_get_time(ts_u, tz);
            cx->x[10] = (uint64_t)ret;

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

    trap_return();
}
