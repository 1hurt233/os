// kernel/batch.h
#ifndef __BATCH_H__
#define __BATCH_H__

#include <stddef.h>
#include <stdint.h>

#define MAX_APP_NUM       16
#define APP_BASE_ADDRESS  0x80400000UL   // 用户程序加载地址
#define APP_SIZE_LIMIT    0x20000UL      // 单个 app 最大大小（按需改）

// void batch_init(void);
// void batch_run_next_app(void);

// 新增

size_t app_num(void);

// 第 i 个应用在内存中的“运行地址”：APP_BASE_ADDRESS + i * APP_SIZE_LIMIT
static inline uintptr_t app_base(size_t app_id) {
    return APP_BASE_ADDRESS + app_id * APP_SIZE_LIMIT;
}

// 启动时一次性把所有应用从 link_app.S 指示的位置拷贝到各自运行地址
void app_load_all(void);

// 根据名字查找 app_id
int app_find_by_name(const char *name);

#endif
