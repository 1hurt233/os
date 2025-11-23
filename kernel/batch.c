#include <stdint.h>
#include "batch.h"
#include "sbi.h"
#include "trap.h"
#include "csr.h"

extern uintptr_t _num_app[];
#define USER_STACK_TOP  0x80800000UL

static TrapContext user_cx;

extern void __restore(void *);   // from trap.S

static void k_putc(char c) {
    sbi_console_putchar(c);
}

static void k_puts(const char *s) {
    while (*s) k_putc(*s++);
}

static void k_puthex(uintptr_t x) {
    const char *hex = "0123456789abcdef";
    k_puts("0x");
    for (int i = (sizeof(uintptr_t)*2-1); i >= 0; i--) {
        int v = (x >> (i*4)) & 0xf;
        k_putc(hex[v]);
    }
}

/* _num_app 在 kernel/link_app.S 里定义：
   布局为：
   [0] = app 数量
   [1] = app_0_start
   [2] = app_1_start
   ...
   [n] = app_{n-1}_start
   [n+1] = app_{n-1}_end
*/


struct AppManager {
    size_t    num_app;
    size_t    current_app;
    uintptr_t app_start[MAX_APP_NUM + 1];   // 多一个 end
};

static struct AppManager app_manager;

/* 自己实现 memset/memcpy，避免依赖 libc */
static void *k_memset(void *dst, int c, size_t n) {
    unsigned char *p = dst;
    while (n--) {
        *p++ = (unsigned char)c;
    }
    return dst;
}

static void *k_memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}



void batch_init(void)
{

    const uintptr_t *p = _num_app;   
    size_t num_app = (size_t)p[0];
    if (num_app > MAX_APP_NUM) {
        num_app = MAX_APP_NUM;
    }

    app_manager.num_app     = num_app;
    app_manager.current_app = 0;

    const uintptr_t *app_start_raw = p + 1;
    for (size_t i = 0; i <= num_app; i++) {
        app_manager.app_start[i] = app_start_raw[i];
    }

    k_puts("[batch] num_app = ");
    k_puthex(num_app);
    k_putc('\n');

    for (size_t i = 0; i < num_app; i++) {
        k_puts("[batch] app ");
        k_putc('0' + i);
        k_puts(" start=");
        k_puthex(app_manager.app_start[i]);
        k_puts(" end=");
        k_puthex(app_manager.app_start[i+1]);
        k_putc('\n');
    }
}


static void load_app(size_t app_id)
{
    if (app_id >= app_manager.num_app) {
        // 所有应用跑完：这里可以关机 / 死循环
        while (1) { }
    }

    // fence.i 清指令缓存（对应教程里的 fence.i）
    asm volatile ("fence.i" ::: "memory");

    // 清空 app 所在内存
    k_memset((void *)APP_BASE_ADDRESS, 0, APP_SIZE_LIMIT);

    // 从内核 .data 里的 app 二进制拷贝到 APP_BASE_ADDRESS
    uintptr_t start = app_manager.app_start[app_id];
    uintptr_t end   = app_manager.app_start[app_id + 1];
    size_t len      = end - start;

    k_memcpy((void *)APP_BASE_ADDRESS, (const void *)start, len);
}

void batch_run_next_app(void)
{
    size_t id = app_manager.current_app;
    app_manager.current_app++;

    k_puts("[batch] run app ");
    k_putc('0' + id);
    k_putc('\n');

    load_app(id);   // 复制二进制到 0x80400000

    /* 构造用户初始 TrapContext */
    // 全部清零
    for (int i = 0; i < 32; i++) {
        user_cx.x[i] = 0;
    }

    user_cx.sepc = APP_BASE_ADDRESS;   // 用户 PC

    // 用户栈
    user_cx.x[2] = USER_STACK_TOP;    // x2 = sp

    // sstatus: SPP=U(0), SPIE=1
    uint64_t sstatus = r_sstatus();
    // 清 SPP 位（bit 8），即设置为 U 模式
    sstatus &= ~(1ULL << 8);
    // 置 SPIE 位（bit 5）=1 开启用户态中断
    sstatus |= (1ULL << 5);
    user_cx.sstatus = sstatus;

    k_puts("[batch] jump to user via __restore\n");

    __restore(&user_cx);

    // 理论上不会回来，如果回来了说明 trap 有问题
    k_puts("[batch] ERROR: returned from __restore\n");
    while (1) {}
}


