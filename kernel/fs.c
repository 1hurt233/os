// kernel/fs.c
#include "fs.h"
#include "task.h"
#include "sbi.h"
#include "efs.h"

// 这里假设 syscall.c 里已经有 copy_to_user / copy_from_user
extern int copy_to_user(PageTable *pt, uintptr_t u_dst,
                        const void *k_src, size_t len);
extern int copy_from_user(PageTable *pt, void *k_dst,
                          uintptr_t u_src, size_t len);

/*======================================================================
 *               简易文件系统适配层 & OSInode 抽象
 *====================================================================*/

// --------- OSInode 抽象：一个“打开着”的文件 + 偏移量 ---------

typedef struct {
    size_t   offset;   // 当前读写偏移
    FsInode *inode;    // easy-fs 的 inode 句柄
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

static OSInode *osinode_alloc(FsInode *inode, int readable, int writable)
{
    for (int i = 0; i < MAX_FD; i++) {
        if (!s_osinode_used[i]) {
            s_osinode_used[i] = 1;
            s_osinode_pool[i].readable       = readable;
            s_osinode_pool[i].writable       = writable;
            s_osinode_pool[i].inner.offset   = 0;
            s_osinode_pool[i].inner.inode    = inode;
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
            if (s_osinode_pool[i].inner.inode) {
                fs_inode_release(s_osinode_pool[i].inner.inode);
            }
            s_osinode_pool[i].inner.inode   = NULL;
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
    if (!osino || !osino->inner.inode) return -1;

    OSInodeInner *inner = &osino->inner;
    size_t total = 0;
    uint8_t kbuf[256];

    while (total < len) {
        size_t chunk = len - total;
        if (chunk > sizeof(kbuf)) chunk = sizeof(kbuf);

        size_t n = fs_inode_read_at(inner->inode,
                                    inner->offset,
                                    kbuf, chunk);
        if (n == 0) break;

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
    if (!osino || !osino->inner.inode) return -1;

    OSInodeInner *inner = &osino->inner;
    size_t total = 0;
    uint8_t kbuf[256];

    while (total < len) {
        size_t chunk = len - total;
        if (chunk > sizeof(kbuf)) chunk = sizeof(kbuf);

        if (copy_from_user(upt, kbuf, u_buf + total, chunk) < 0) {
            return -1;
        }

        size_t n = fs_inode_write_at(inner->inode,
                                     inner->offset,
                                     kbuf, chunk);
        if (n == 0) break;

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

// 在 easy-fs 里打开一个文件，返回挂好 OSInode 的 File*
File *fs_open_file(const char *name, int flags)
{
    int readable = 0, writable = 0;
    openflags_to_rw(flags, &readable, &writable);

    FsInode *root = efs_root_inode();
    FsInode *inode = fs_inode_find(root, name);

    if (flags & O_CREATE) {
        if (inode) {
            if (flags & O_TRUNC) {
                fs_inode_clear(inode);
            }
        } else {
            inode = fs_inode_create(root, name);
            if (!inode) return NULL;
        }
    } else {
        if (!inode) {
            return NULL;
        }
        if (flags & O_TRUNC) {
            fs_inode_clear(inode);
        }
    }

    // 构造 OSInode + File
    OSInode *osino = osinode_alloc(inode, readable, writable);
    if (!osino) return NULL;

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

// 从 OSInode 把整个文件读入 buf，返回实际大小；
// 如果超过 buf 大小，返回 0 表示失败
// 适配 fs.h 声明：参数改成 File*
size_t file_read_all(File *f, uint8_t *buf, size_t buf_cap)
{
    if (!f || f->type != FD_INODE || !f->inner) {
        return 0;
    }
    OSInode *osino = (OSInode *)f->inner;
    if (!osino->inner.inode) {
        return 0;
    }

    size_t total = 0;
    uint8_t tmp[512];

    // 保存原来的 offset，读完再恢复，避免影响别处顺序读写
    size_t saved_off = osino->inner.offset;
    osino->inner.offset = 0;

    while (1) {
        size_t n = fs_inode_read_at(osino->inner.inode,
                                    osino->inner.offset,
                                    tmp, sizeof(tmp));
        if (n == 0) {
            break;  // EOF
        }
        if (total + n > buf_cap) {
            total = 0;      // 表示出错
            break;
        }
        // 简易 memcpy
        for (size_t i = 0; i < n; i++) {
            buf[total + i] = tmp[i];
        }
        osino->inner.offset += n;
        total += n;
    }

    osino->inner.offset = saved_off;
    return total;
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

void test_read_one_script(void)
{
    // 这里路径按测例盘的实际结构调整
    const char *path = "/musl/basic_testcode.sh";

    File *f = fs_open_file(path, O_RDONLY);
    if (!f) {
        k_puts("open failed\r\n");
        return;
    }

    static uint8_t buf[4096];
    size_t n = file_read_all(f, buf, sizeof(buf) - 1);
    buf[n] = '\0';

    k_puts("read bytes: ");
    char hex[16];
    int i = 0;
    size_t v = n;
    if (v == 0) hex[i++] = '0';
    else {
        while(v > 0) {
            int d = v % 16;
            hex[i++] = (d < 10) ? ('0' + d) : ('a' + d - 10);
            v /= 16;
        }
    }
    while(i > 0) { char c=hex[--i]; char s[2]={c,0}; k_puts(s); }
    k_puts("\r\n");

    k_puts("== first chunk of script ==\r\n");
    k_puts((char *)buf);
    k_puts("\r\n== end ==\r\n");

    fs_file_close(f);
}
