// kernel/batch.h
#ifndef __BATCH_H__
#define __BATCH_H__

#include <stddef.h>
#include <stdint.h>

#define MAX_APP_NUM       16
#define APP_BASE_ADDRESS  0x80400000UL   // 用户程序加载地址
#define APP_SIZE_LIMIT    0x20000UL      // 单个 app 最大大小（按需改）

void batch_init(void);
void batch_run_next_app(void);

#endif
