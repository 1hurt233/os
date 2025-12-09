// kernel/fs.h
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "mmu.h"   // PageTable

// 先前向声明，避免头文件互相 include 打架
struct Task;

typedef struct File File;

// 文件的“多态接口”——像 Rust 里的 trait，那边第 6 章描述的是一样的思想:contentReference[oaicite:7]{index=7}
typedef long (*file_read_fn)(File *f, PageTable *upt,
                             uintptr_t u_buf, size_t len);
typedef long (*file_write_fn)(File *f, PageTable *upt,
                              uintptr_t u_buf, size_t len);

typedef enum {
    FD_NONE = 0,
    FD_STDIN,
    FD_STDOUT,
    FD_STDERR,
    FD_INODE,      // 以后真正的磁盘文件会用到
} FileType;

struct File {
    FileType      type;      // 类型：终端输入/输出/普通文件等
    int           readable;  // 能不能读
    int           writable;  // 能不能写
    int           ref_cnt;   // 引用计数，后面 fork/管道会用到

    file_read_fn  read;      // 指向具体实现的函数
    file_write_fn write;
    void         *inner;     // 里面挂真正的数据结构，比如 OSInode*
};

// 标准 IO 的“构造函数”
File *file_new_stdin(void);
File *file_new_stdout(void);

// 和 Task 相关的 fd 表操作 写在Task.c
int   task_alloc_fd(struct Task *t, File *f);   // 找一个空 fd，放进去
File *task_get_file(struct Task *t, int fd);
void  task_dup_fd_table(struct Task *child, struct Task *parent);
void  task_close_all_files(struct Task *t);

// 给 syscall.c 用的 close 接口
long sys_close_fd(int fd);
