// kernel/fs.c
#include "fs.h"
#include "task.h"
#include "sbi.h"

// 这里假设 syscall.c 里已经有 copy_to_user / copy_from_user
extern int copy_to_user(PageTable *pt, uintptr_t u_dst,
                        const void *k_src, size_t len);
extern int copy_from_user(PageTable *pt, void *k_dst,
                          uintptr_t u_src, size_t len);

/*======================================================================
 *               简易内存文件系统 & OSInode 抽象
 *
 * 这一部分对应 rCore 第六章里：
 *   - OSInode / OSInodeInner
 *   - open_file(name, flags)
 *   - 给 File 抽象实现 read / write
 *
 * 不同的是：这里底层不是 easy-fs + 磁盘，而是一个“内存里的玩具 FS”：
 *   - 用一个静态数组 MemFile 表示所有文件
 *   - 每个文件有名字 + 固定大小的数据区
 *   - 方便你先把“接口层”打通，后面再换成真正的 easy-fs
 *====================================================================*/

// --------- 小工具：本地 memcpy/memset，避免依赖 libc ---------

static void fs_memset(void *dst, int c, size_t n)
{
    unsigned char *p = (unsigned char *)dst;
    while (n--) {
        *p++ = (unsigned char)c;
    }
}

static void fs_memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) {
        *d++ = *s++;
    }
}

// --------- 内存中的“磁盘文件” ---------

#define FS_MAX_FILES      16
#define FS_MAX_NAME_LEN   32
#define FS_MAX_FILE_SIZE  4096   // 每个文件最多 4KiB，够测试用

typedef struct {
    int     used;
    char    name[FS_MAX_NAME_LEN];
    size_t  size;
    uint8_t data[FS_MAX_FILE_SIZE];
} MemFile;

static MemFile s_mem_files[FS_MAX_FILES];

// 按名字查找已有文件
static MemFile *memfile_find(const char *name)
{
    for (int i = 0; i < FS_MAX_FILES; i++) {
        if (!s_mem_files[i].used) {
            continue;
        }
        const char *a = s_mem_files[i].name;
        const char *b = name;
        int same = 1;
        while (*a || *b) {
            if (*a != *b) {
                same = 0;
                break;
            }
            a++;
            b++;
        }
        if (same) {
            return &s_mem_files[i];
        }
    }
    return NULL;
}

// 创建新文件
static MemFile *memfile_create(const char *name)
{
    for (int i = 0; i < FS_MAX_FILES; i++) {
        if (!s_mem_files[i].used) {
            MemFile *mf = &s_mem_files[i];
            mf->used = 1;
            mf->size = 0;
            fs_memset(mf->data, 0, FS_MAX_FILE_SIZE);

            // 拷贝文件名
            size_t j = 0;
            while (j + 1 < FS_MAX_NAME_LEN && name[j]) {
                mf->name[j] = name[j];
                j++;
            }
            mf->name[j] = '\0';
            return mf;
        }
    }
    return NULL;
}

// 清空文件内容（对应 rCore 里的 inode.clear()）
static void memfile_clear(MemFile *mf)
{
    if (!mf) return;
    mf->size = 0;
    fs_memset(mf->data, 0, FS_MAX_FILE_SIZE);
}

// 从 offset 开始读 len 字节到 dst，返回实际读取字节数
static size_t memfile_read_at(MemFile *mf, size_t offset,
                              void *dst, size_t len)
{
    if (!mf) return 0;
    if (offset >= mf->size) {
        return 0;
    }
    size_t remain = mf->size - offset;
    if (len > remain) {
        len = remain;
    }
    if (len == 0) {
        return 0;
    }
    fs_memcpy(dst, mf->data + offset, len);
    return len;
}

// 从 offset 开始把 src 的 len 字节写入文件，返回实际写入字节数
static size_t memfile_write_at(MemFile *mf, size_t offset,
                               const void *src, size_t len)
{
    if (!mf) return 0;
    if (offset >= FS_MAX_FILE_SIZE) {
        return 0;
    }
    size_t space = FS_MAX_FILE_SIZE - offset;
    if (len > space) {
        len = space;
    }
    if (len == 0) {
        return 0;
    }
    fs_memcpy(mf->data + offset, src, len);
    if (mf->size < offset + len) {
        mf->size = offset + len;
    }
    return len;
}

// --------- OSInode 抽象：一个“打开着”的文件 + 偏移量 ---------

typedef struct {
    size_t   offset;   // 当前读写偏移
    MemFile *memfile;  // 底层的“磁盘文件”
} OSInodeInner;

typedef struct {
    int           readable;
    int           writable;
    OSInodeInner  inner;
} OSInode;

// OSInode & File 的静态池：最多同时打开 MAX_FD 个普通文件
static OSInode s_osinode_pool[MAX_FD];
static uint8_t s_osinode_used[MAX_FD];

static File    s_file_pool[MAX_FD];
static uint8_t s_file_used[MAX_FD];

static OSInode *osinode_alloc(MemFile *mf, int readable, int writable)
{
    for (int i = 0; i < MAX_FD; i++) {
        if (!s_osinode_used[i]) {
            s_osinode_used[i] = 1;
            s_osinode_pool[i].readable       = readable;
            s_osinode_pool[i].writable       = writable;
            s_osinode_pool[i].inner.offset   = 0;
            s_osinode_pool[i].inner.memfile  = mf;
            return &s_osinode_pool[i];
        }
    }
    return NULL;
}

static void osinode_free(OSInode *ino)
{
    if (!ino) return;
    for (int i = 0; i < MAX_FD; i++) {
        if (&s_osinode_pool[i] == ino) {
            s_osinode_used[i] = 0;
            s_osinode_pool[i].inner.memfile = NULL;
            s_osinode_pool[i].inner.offset  = 0;
            break;
        }
    }
}

static File *fs_file_alloc(void)
{
    for (int i = 0; i < MAX_FD; i++) {
        if (!s_file_used[i]) {
            s_file_used[i] = 1;
            return &s_file_pool[i];
        }
    }
    return NULL;
}

static void fs_file_free(File *f)
{
    if (!f) return;
    for (int i = 0; i < MAX_FD; i++) {
        if (&s_file_pool[i] == f) {
            s_file_used[i] = 0;
            break;
        }
    }
}

// 供外部使用的“真正关闭”一个文件的函数
void fs_file_close(File *f)
{
    if (!f) return;
    if (f->type == FD_INODE) {
        OSInode *osino = (OSInode *)f->inner;
        osinode_free(osino);
        fs_file_free(f);
    }
    // 对于 stdin/stdout/stderr，什么都不用做
}

// OSInode 实现 File 接口的 read/write

static long inode_read(File *f, PageTable *upt,
                       uintptr_t u_buf, size_t len)
{
    OSInode *osino = (OSInode *)f->inner;
    if (!osino || !osino->inner.memfile) {
        return -1;
    }

    OSInodeInner *inner = &osino->inner;
    size_t total = 0;
    uint8_t kbuf[256];

    while (total < len) {
        size_t chunk = len - total;
        if (chunk > sizeof(kbuf)) {
            chunk = sizeof(kbuf);
        }

        size_t n = memfile_read_at(inner->memfile, inner->offset,
                                   kbuf, chunk);
        if (n == 0) {
            break;  // EOF
        }

        if (copy_to_user(upt, u_buf + total, kbuf, n) < 0) {
            return -1;
        }

        inner->offset += n;
        total += n;
    }

    return (long)total;
}

static long inode_write(File *f, PageTable *upt,
                        uintptr_t u_buf, size_t len)
{
    OSInode *osino = (OSInode *)f->inner;
    if (!osino || !osino->inner.memfile) {
        return -1;
    }

    OSInodeInner *inner = &osino->inner;
    size_t total = 0;
    uint8_t kbuf[256];

    while (total < len) {
        size_t chunk = len - total;
        if (chunk > sizeof(kbuf)) {
            chunk = sizeof(kbuf);
        }

        if (copy_from_user(upt, kbuf, u_buf + total, chunk) < 0) {
            return -1;
        }

        size_t n = memfile_write_at(inner->memfile, inner->offset,
                                    kbuf, chunk);
        if (n == 0) {
            break;  // 文件写满
        }

        inner->offset += n;
        total += n;
    }

    return (long)total;
}

// 内部：根据 flags 计算 readable / writable
static void openflags_to_rw(int flags, int *preadable, int *pwritable)
{
    int r = 0, w = 0;
    if ((flags & (O_WRONLY | O_RDWR)) == 0) {
        // 既没 WRONLY 又没 RDWR => 只读
        r = 1;
    } else if (flags & O_WRONLY) {
        w = 1;
    } else { // RDWR
        r = 1;
        w = 1;
    }
    *preadable = r;
    *pwritable = w;
}

// 在“内存文件系统”里打开一个文件，返回挂好 OSInode 的 File*
File *fs_open_file(const char *name, int flags)
{
    int readable = 0, writable = 0;
    openflags_to_rw(flags, &readable, &writable);

    MemFile *mf = memfile_find(name);

    if (flags & O_CREATE) {
        if (mf) {
            if (flags & O_TRUNC) {
                memfile_clear(mf);
            }
        } else {
            mf = memfile_create(name);
            if (!mf) {
                return NULL;
            }
        }
    } else {
        if (!mf) {
            // 不存在且没要求创建
            return NULL;
        }
        if (flags & O_TRUNC) {
            memfile_clear(mf);
        }
    }

    OSInode *osino = osinode_alloc(mf, readable, writable);
    if (!osino) {
        return NULL;
    }

    File *f = fs_file_alloc();
    if (!f) {
        osinode_free(osino);
        return NULL;
    }

    f->type     = FD_INODE;
    f->readable = readable;
    f->writable = writable;
    f->ref_cnt  = 0;          // 由 task_alloc_fd / sys_open 设置
    f->read     = readable ? inode_read  : NULL;
    f->write    = writable ? inode_write : NULL;
    f->inner    = osino;

    return f;
}

/*======================================================================
 *                           标准输入 / 输出
 *====================================================================*/

// ==== 标准输入：从 SBI 控制台读一个字符 ====

static long stdin_read(File *f, PageTable *upt,
                       uintptr_t u_buf, size_t len)
{
    (void)f;
    if (len == 0) return 0;

    int ch;
    // 简单起见：忙等直到读到一个字符
    do {
        ch = sbi_console_getchar();
    } while (ch == -1);

    uint8_t c = (uint8_t)ch;
    if (copy_to_user(upt, u_buf, &c, 1) < 0) {
        return -1;
    }
    return 1;
}

// 对 stdin 写暂时没有意义，直接返回错误
static long stdin_write(File *f, PageTable *upt,
                        uintptr_t u_buf, size_t len)
{
    (void)f; (void)upt; (void)u_buf; (void)len;
    return -1;
}

File *file_new_stdin(void)
{
    static File stdin_file = {
        .type     = FD_STDIN,
        .readable = 1,
        .writable = 0,
        .ref_cnt  = 1,
        .read     = stdin_read,
        .write    = stdin_write,
        .inner    = NULL,
    };
    return &stdin_file;
}

// ==== 标准输出：从用户空间拷一段数据出来，用 SBI 打印 ====

static long stdout_read(File *f, PageTable *upt,
                        uintptr_t u_buf, size_t len)
{
    (void)f; (void)upt; (void)u_buf; (void)len;
    return -1;
}

static long stdout_write(File *f, PageTable *upt,
                         uintptr_t u_buf, size_t len)
{
    (void)f;
    if (len == 0) return 0;

    uint8_t buf[256];   // 分段拷贝，避免栈爆
    size_t written = 0;

    while (written < len) {
        size_t chunk = len - written;
        if (chunk > sizeof(buf)) {
            chunk = sizeof(buf);
        }

        if (copy_from_user(upt, buf, u_buf + written, chunk) < 0) {
            return -1;
        }

        for (size_t i = 0; i < chunk; i++) {
            sbi_console_putchar(buf[i]);
        }
        written += chunk;
    }
    return (long)written;
}

File *file_new_stdout(void)
{
    static File stdout_file = {
        .type     = FD_STDOUT,
        .readable = 0,
        .writable = 1,
        .ref_cnt  = 1,
        .read     = stdout_read,
        .write    = stdout_write,
        .inner    = NULL,
    };
    return &stdout_file;
}

/*======================================================================
 *                        Task 里的 fd_table 管理
 *====================================================================*/

// 将文件挂载到进程的 fd_table
int task_alloc_fd(Task *t, File *f)
{
    for (int i = 0; i < MAX_FD; i++) {
        if (t->fd_table[i] == NULL) {
            t->fd_table[i] = f;
            f->ref_cnt++;
            return i;
        }
    }
    return -1;
}

// 根据 fd 号返回某进程的文件
File *task_get_file(Task *t, int fd)
{
    if (fd < 0 || fd >= MAX_FD) return NULL;
    return t->fd_table[fd];
}

// 将父进程的 fd_table 传递给子进程（浅拷贝 + 引用计数递增）
void task_dup_fd_table(Task *child, Task *parent)
{
    for (int i = 0; i < MAX_FD; i++) {
        child->fd_table[i] = parent->fd_table[i];
        if (child->fd_table[i]) {
            child->fd_table[i]->ref_cnt++;
        }
    }
}

// 将进程的 fd_table 置空，并在需要时释放 FD_INODE 相关资源
void task_close_all_files(Task *t)
{
    for (int i = 0; i < MAX_FD; i++) {
        File *f = t->fd_table[i];
        if (!f) continue;

        t->fd_table[i] = NULL;
        f->ref_cnt--;

        if (f->type == FD_INODE && f->ref_cnt <= 0) {
            fs_file_close(f);
        }
    }
}

// 关闭“当前进程”的一个 fd（供 sys_close 使用）
long sys_close_fd(int fd)
{
    Task *t = task_current();
    if (!t) return -1;
    if (fd < 0 || fd >= MAX_FD) return -1;

    File *f = t->fd_table[fd];
    if (!f) return -1;

    t->fd_table[fd] = NULL;
    f->ref_cnt--;

    if (f->type == FD_INODE && f->ref_cnt <= 0) {
        fs_file_close(f);
    }

    return 0;
}
