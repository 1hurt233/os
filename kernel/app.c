#include <stdint.h>
#include "app.h"
#include "sbi.h"
#include "trap.h"
#include "csr.h"
extern uintptr_t _num_app[];
extern char _app_names[];
#define USER_STACK_TOP  0x80800000UL
static TrapContext user_cx;
extern void __restore(void *);   // from trap.S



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
    const char *app_names[MAX_APP_NUM];
};

static struct AppManager app_manager;

// 根据名字查找 app_id
int app_find_by_name(const char *name) {
    for (size_t i = 0; i < app_manager.num_app; i++) {
        const char *n = app_manager.app_names[i];
        const char *p = name;
        // 简单的字符串比较
        while (*n && *p && *n == *p) {
            n++; p++;
        }
        if (*n == '\0' && *p == '\0') {
            return (int)i;
        }
    }
    return -1;
}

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



void app_init(void)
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

    // 解析 app names
    const char *name_ptr = _app_names;
    for (size_t i = 0; i < num_app; i++) {
        app_manager.app_names[i] = name_ptr;
        // Skip current string
        while (*name_ptr != '\0') name_ptr++;
        name_ptr++; // skip \0
    }

    k_puts("[app_init] num_app = ");
    k_puthex(num_app);
    k_putc('\n');

    for (size_t i = 0; i < num_app; i++) {
        k_puts("[app_init] app ");
        k_putc('0' + i);
        k_puts(" start=");
        k_puthex(app_manager.app_start[i]);
        k_puts(" end=");
        k_puthex(app_manager.app_start[i+1]);
        k_putc('\n');
    }

}

size_t app_num(void) {
    if (app_manager.num_app == NULL) {
        app_init();
    }
    return app_manager.num_app;
}

void app_load_all()
{

    k_puts("app loading...\n");
    app_init();

    for (size_t i = 0; i < app_manager.num_app; i++) {
        uintptr_t start = app_manager.app_start[i];
        uintptr_t end   = app_manager.app_start[i + 1];
        size_t len      = (size_t)(end - start);

        uintptr_t base = app_base(i);

        // 1) 清空该 app 对应的整个预留空间
        k_memset((void *)base, 0, APP_SIZE_LIMIT);

        // 2) 把 .data 里打包的 app 二进制搬过去
        k_memcpy((void *)base, (const void *)start, len);
    }

    // 刷新指令缓存，防止 CPU 执行到旧指令
    __asm__ volatile("fence.i" ::: "memory");
    k_puts("loading done\n");
}


