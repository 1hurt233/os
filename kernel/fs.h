// kernel/fs.h
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "mmu.h"   // PageTable

// 先前向声明，避免头文件互相 include 打架
struct Task;

typedef struct File File;

typedef struct {
    uint64_t st_dev;
    uint64_t st_ino;
    uint32_t st_mode;
    uint32_t st_nlink;
    uint32_t st_uid;
    uint32_t st_gid;
    uint64_t st_rdev;
    unsigned long __pad;
    long     st_size;
    uint32_t st_blksize;
    int      __pad2;
    uint64_t st_blocks;
    long     st_atime_sec;
    long     st_atime_nsec;
    long     st_mtime_sec;
    long     st_mtime_nsec;
    long     st_ctime_sec;
    long     st_ctime_nsec;
    unsigned __unused[2];
} KStat;

// 文件的“多态接口”——像 Rust 里的 trait：任何实现了 read/write 的对象
// 都可以挂在 File 上，通过同一套 sys_read/sys_write 访问。
typedef long (*file_read_fn)(File *f, PageTable *upt,
                             uintptr_t u_buf, size_t len);
typedef long (*file_write_fn)(File *f, PageTable *upt,
                              uintptr_t u_buf, size_t len);

// 文件类型：标准输入输出、以及普通 inode 文件
typedef enum {
    FD_NONE = 0,
    FD_STDIN,
    FD_STDOUT,
    FD_STDERR,
    FD_INODE,      // 普通文件
    FD_DIR,        // 目录（用于 openat(dirfd, ...)）
    FD_PIPE,       // 管道
    FD_PROC,       // /proc 伪文件
    FD_EMBED,      // 内核内置只读文件（供动态链接器/预加载）
} FileType;

// File 结构：内核统一的“文件”抽象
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

// 打开文件的 flags，仿照 rCore 的 OpenFlags
enum {
    O_RDONLY = 0,
    O_WRONLY = 1 << 0,
    O_RDWR   = 1 << 1,
    O_CREATE = 0x40,     // Linux O_CREAT
    O_TRUNC  = 0x200,    // Linux O_TRUNC
    O_DIRECTORY = 0x10000, // Linux O_DIRECTORY
};

// 在内核中打开一个文件名对应的文件（目前用内存文件系统实现）
File *fs_open_file(const char *name, int flags);
File *fs_open_dir(const char *name);
File *fs_open_proc(const char *path);

// 关闭一个 File（只真正释放 FD_INODE 对应的资源）
void fs_file_close(File *f);

// 和 Task 相关的 fd 表操作（实现在 fs.c）
int   task_alloc_fd(struct Task *t, File *f);   // 找一个空 fd，放进去
File *task_get_file(struct Task *t, int fd);
void  task_dup_fd_table(struct Task *child, struct Task *parent);
void  task_close_all_files(struct Task *t);

// 给 syscall.c 用的 close 接口（关闭当前进程的某个 fd）
long sys_close_fd(int fd);

// 新增：从 OSInode 读取全部内容（只给内核用）
// 需要暴露 OSInode 的定义给外部吗？这里用 void* 规避，或者在 .c 里实现
// 简单起见，我们在 fs.h 不暴露 OSInode，但暴露这个 helper，让调用者传 File* 进来
// 或者直接把 File->inner 强转。为了类型安全，这里最好还是要在 .h 暴露一点 OSInode 的概念，或者把函数参数改成 File*
// 我们按 fs_info4.txt 建议，参数是 OSInode*，但这需要 OSInode 对外可见。
// 为了不破坏封装，我们可以改成 osinode_read_all(File *f, ...)
size_t file_read_all(File *f, uint8_t *buf, size_t buf_cap);
size_t fs_read_at(File *f, size_t offset, void *dst, size_t len);
int    fs_fstat(File *f, KStat *st);
int64_t fs_lseek(File *f, int64_t offset, int whence);
int64_t fs_ftruncate(File *f, uint64_t size);
int    pipe_create(File **out_rd, File **out_wr);
int    pipe_create_duplex(File **out_rw);

// 从 File 里提取一个可读的绝对路径（仅对 FD_INODE/FD_DIR 生效）
int fs_file_get_path(File *f, char *buf, size_t cap);
