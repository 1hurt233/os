// kernel/fs.c
#include "fs.h"
#include "task.h"
#include "sbi.h"
#include "csr.h"
#include "efs.h"
#include "ext4.h"
#include "string.h"
#include "ext4.h"
#include "kerrno.h"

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

// 简易管道实现
typedef struct {
    uint8_t buf[4096];
    size_t  head;
    size_t  tail;
    size_t  count;
    int     read_open;
    int     write_open;
} Pipe;

static Pipe s_pipe_pool[MAX_FD];
static uint8_t s_pipe_used[MAX_FD];

typedef struct {
    char   data[512];
    size_t size;
    size_t offset;
} ProcFile;

static ProcFile s_proc_pool[32];
static uint8_t  s_proc_used[32];

typedef struct {
    const uint8_t *data;
    size_t size;
    size_t offset;
} EmbedFile;

static EmbedFile s_embed_pool[8];
static uint8_t   s_embed_used[8];

static EmbedFile *embed_alloc(const uint8_t *data, size_t size)
{
    if (!data || size == 0) return NULL;
    for (int i = 0; i < (int)(sizeof(s_embed_used) / sizeof(s_embed_used[0])); i++) {
        if (!s_embed_used[i]) {
            s_embed_used[i] = 1;
            s_embed_pool[i].data = data;
            s_embed_pool[i].size = size;
            s_embed_pool[i].offset = 0;
            return &s_embed_pool[i];
        }
    }
    return NULL;
}

static void embed_free(EmbedFile *e)
{
    if (!e) return;
    for (int i = 0; i < (int)(sizeof(s_embed_pool) / sizeof(s_embed_pool[0])); i++) {
        if (&s_embed_pool[i] == e) {
            s_embed_used[i] = 0;
            s_embed_pool[i].data = NULL;
            s_embed_pool[i].size = 0;
            s_embed_pool[i].offset = 0;
            return;
        }
    }
}

static ProcFile *proc_alloc(void)
{
    for (int i = 0; i < (int)(sizeof(s_proc_used) / sizeof(s_proc_used[0])); i++) {
        if (!s_proc_used[i]) {
            s_proc_used[i] = 1;
            memset(&s_proc_pool[i], 0, sizeof(s_proc_pool[i]));
            return &s_proc_pool[i];
        }
    }
    return NULL;
}

static void proc_free(ProcFile *p)
{
    if (!p) return;
    for (int i = 0; i < (int)(sizeof(s_proc_pool) / sizeof(s_proc_pool[0])); i++) {
        if (&s_proc_pool[i] == p) {
            s_proc_used[i] = 0;
            memset(&s_proc_pool[i], 0, sizeof(s_proc_pool[i]));
            return;
        }
    }
}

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

static Pipe *pipe_alloc(void)
{
    for (int i = 0; i < MAX_FD; i++) {
        if (!s_pipe_used[i]) {
            s_pipe_used[i] = 1;
            memset(&s_pipe_pool[i], 0, sizeof(Pipe));
            s_pipe_pool[i].read_open = 1;
            s_pipe_pool[i].write_open = 1;
            return &s_pipe_pool[i];
        }
    }
    return NULL;
}

static void pipe_free(Pipe *p)
{
    if (!p) return;
    for (int i = 0; i < MAX_FD; i++) {
        if (&s_pipe_pool[i] == p) {
            s_pipe_used[i] = 0;
            memset(&s_pipe_pool[i], 0, sizeof(Pipe));
            return;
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
    } else if (f->type == FD_DIR) {
        FsInode *inode = (FsInode *)f->inner;
        fs_inode_release(inode);
        fs_file_free(f);
    } else if (f->type == FD_PROC) {
        ProcFile *pf = (ProcFile *)f->inner;
        proc_free(pf);
        fs_file_free(f);
    } else if (f->type == FD_EMBED) {
        EmbedFile *ef = (EmbedFile *)f->inner;
        embed_free(ef);
        fs_file_free(f);
    } else if (f->type == FD_PIPE) {
        Pipe *p = (Pipe *)f->inner;
        if (p) {
            if (f->readable) p->read_open = 0;
            if (f->writable) p->write_open = 0;
            if (!p->read_open && !p->write_open) {
                pipe_free(p);
            }
        }
        fs_file_free(f);
    }
    // 对于 stdin/stdout/stderr，什么都不用做
}

// OSInode 实现 File 接口的 read/write

static long inode_read(File *f, PageTable *upt,
                       uintptr_t u_buf, size_t len)
{
    OSInode *osino = (OSInode *)f->inner;
    if (!osino || !osino->inner.inode) return -EIO;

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

        int rc = copy_to_user(upt, u_buf + total, kbuf, n);
        if (rc < 0) {
            return rc;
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
    if (!osino || !osino->inner.inode) return -EIO;

    OSInodeInner *inner = &osino->inner;
    size_t total = 0;
    uint8_t kbuf[256];

    while (total < len) {
        size_t chunk = len - total;
        if (chunk > sizeof(kbuf)) chunk = sizeof(kbuf);

        int rc = copy_from_user(upt, kbuf, u_buf + total, chunk);
        if (rc < 0) {
            return rc;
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

static long embed_read(File *f, PageTable *upt, uintptr_t u_buf, size_t len);

// 在 easy-fs 里打开一个文件，返回挂好 OSInode 的 File*
File *fs_open_file(const char *name, int flags)
{
    extern const uint8_t _binary_target_hurtos_sbrkfix_so_start[];
    extern const uint8_t _binary_target_hurtos_sbrkfix_so_end[];

    if (name && strcmp(name, "/musl/lib/hurtos_sbrkfix.so") == 0) {
        // 内核内置只读文件：仅允许读打开
        if (flags & (O_CREATE | O_TRUNC | O_WRONLY | O_RDWR)) {
            return NULL;
        }

        size_t sz = (size_t)(_binary_target_hurtos_sbrkfix_so_end -
                             _binary_target_hurtos_sbrkfix_so_start);
        EmbedFile *ef = embed_alloc(_binary_target_hurtos_sbrkfix_so_start, sz);
        if (!ef) return NULL;

        File *f = fs_file_alloc();
        if (!f) {
            embed_free(ef);
            return NULL;
        }

        f->type     = FD_EMBED;
        f->readable = 1;
        f->writable = 0;
        f->ref_cnt  = 0;
        f->read     = embed_read;
        f->write    = NULL;
        f->inner    = ef;
        return f;
    }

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
    if (!osino) {
        fs_inode_release(inode);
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

File *fs_open_dir(const char *name)
{
    FsInode *root = efs_root_inode();
    FsInode *inode = fs_dir_find(root, name);
    if (!inode) return NULL;

    File *f = fs_file_alloc();
    if (!f) {
        fs_inode_release(inode);
        return NULL;
    }

    f->type     = FD_DIR;
    f->readable = 0;
    f->writable = 0;
    f->ref_cnt  = 0;
    f->read     = NULL;
    f->write    = NULL;
    f->inner    = inode;
    return f;
}

static long proc_read(File *f, PageTable *upt, uintptr_t u_buf, size_t len)
{
    if (!f || !upt || !f->inner) return -EFAULT;

    ProcFile *pf = (ProcFile *)f->inner;
    if (pf->offset >= pf->size) {
        return 0;
    }

    size_t remain = pf->size - pf->offset;
    if (len > remain) {
        len = remain;
    }

    int rc = copy_to_user(upt, u_buf, pf->data + pf->offset, len);
    if (rc < 0) return rc;
    pf->offset += len;
    return (long)len;
}

static size_t proc_append_str(char *dst, size_t cap, size_t off, const char *s)
{
    if (!dst || cap == 0) return off;
    if (!s) return off;
    while (off + 1 < cap && *s) {
        dst[off++] = *s++;
    }
    return off;
}

static size_t proc_append_u64_dec(char *dst, size_t cap, size_t off, uint64_t v)
{
    char tmp[32];
    int i = 0;
    if (v == 0) {
        tmp[i++] = '0';
    } else {
        while (v > 0 && i < (int)sizeof(tmp)) {
            tmp[i++] = (char)('0' + (v % 10));
            v /= 10;
        }
    }
    while (i > 0 && off + 1 < cap) {
        dst[off++] = tmp[--i];
    }
    return off;
}

static long embed_read(File *f, PageTable *upt, uintptr_t u_buf, size_t len)
{
    if (!f || !upt || !f->inner) return -EFAULT;

    EmbedFile *ef = (EmbedFile *)f->inner;
    if (!ef->data || ef->offset >= ef->size) {
        return 0;
    }

    size_t remain = ef->size - ef->offset;
    if (len > remain) {
        len = remain;
    }

    int rc = copy_to_user(upt, u_buf, ef->data + ef->offset, len);
    if (rc < 0) return rc;
    ef->offset += len;
    return (long)len;
}

File *fs_open_proc(const char *path)
{
    if (!path) return NULL;

    ProcFile *pf = NULL;
    if (strcmp(path, "/proc/meminfo") == 0) {
        pf = proc_alloc();
        if (!pf) return NULL;
        const char *content =
            "MemTotal:       131072 kB\n"
            "MemFree:         65536 kB\n"
            "MemAvailable:    65536 kB\n"
            "Cached:              0 kB\n"
            "SwapTotal:           0 kB\n"
            "SwapFree:            0 kB\n";
        size_t n = strlen(content);
        if (n >= sizeof(pf->data)) n = sizeof(pf->data) - 1;
        memcpy(pf->data, content, n);
        pf->data[n] = '\0';
        pf->size = n;
        pf->offset = 0;
    } else if (strcmp(path, "/proc/cpuinfo") == 0) {
        pf = proc_alloc();
        if (!pf) return NULL;
        const char *content =
            "processor\t: 0\n"
            "hart\t\t: 0\n"
            "isa\t\t: rv64imafdc\n"
            "mmu\t\t: sv39\n";
        size_t n = strlen(content);
        if (n >= sizeof(pf->data)) n = sizeof(pf->data) - 1;
        memcpy(pf->data, content, n);
        pf->data[n] = '\0';
        pf->size = n;
        pf->offset = 0;
    } else if (strcmp(path, "/proc/sys/vm/min_free_kbytes") == 0) {
        pf = proc_alloc();
        if (!pf) return NULL;
        const char *content = "65536\n";
        size_t n = strlen(content);
        if (n >= sizeof(pf->data)) n = sizeof(pf->data) - 1;
        memcpy(pf->data, content, n);
        pf->data[n] = '\0';
        pf->size = n;
        pf->offset = 0;
    } else if (strcmp(path, "/proc/sys/kernel/pid_max") == 0) {
        pf = proc_alloc();
        if (!pf) return NULL;
        const char *content = "4194304\n";
        size_t n = strlen(content);
        if (n >= sizeof(pf->data)) n = sizeof(pf->data) - 1;
        memcpy(pf->data, content, n);
        pf->data[n] = '\0';
        pf->size = n;
        pf->offset = 0;
    } else if (strcmp(path, "/proc/self/status") == 0) {
        pf = proc_alloc();
        if (!pf) return NULL;

        Task *t = task_current();
        uint64_t pid = t ? (uint64_t)t->pid : 0;
        uint64_t ppid = (t && t->parent_pid > 0) ? (uint64_t)t->parent_pid : 0;
        uint64_t uid = t ? (uint64_t)t->uid : 0;
        uint64_t euid = t ? (uint64_t)t->euid : 0;
        uint64_t suid = t ? (uint64_t)t->suid : 0;
        uint64_t gid = t ? (uint64_t)t->gid : 0;
        uint64_t egid = t ? (uint64_t)t->egid : 0;
        uint64_t sgid = t ? (uint64_t)t->sgid : 0;

        size_t off = 0;
        off = proc_append_str(pf->data, sizeof(pf->data), off, "Name:\thurtos\n");
        off = proc_append_str(pf->data, sizeof(pf->data), off, "State:\tR (running)\n");

        off = proc_append_str(pf->data, sizeof(pf->data), off, "Tgid:\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, pid);
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\n");

        off = proc_append_str(pf->data, sizeof(pf->data), off, "Pid:\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, pid);
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\n");

        off = proc_append_str(pf->data, sizeof(pf->data), off, "PPid:\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, ppid);
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\n");

        off = proc_append_str(pf->data, sizeof(pf->data), off, "Uid:\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, uid);
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, euid);
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, suid);
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, euid); // fsuid
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\n");

        off = proc_append_str(pf->data, sizeof(pf->data), off, "Gid:\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, gid);
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, egid);
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, sgid);
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\t");
        off = proc_append_u64_dec(pf->data, sizeof(pf->data), off, egid); // fsgid
        off = proc_append_str(pf->data, sizeof(pf->data), off, "\n");

        off = proc_append_str(pf->data, sizeof(pf->data), off, "Threads:\t1\n");

        pf->data[off] = '\0';
        pf->size = off;
        pf->offset = 0;
    } else {
        return NULL;
    }

    File *f = fs_file_alloc();
    if (!f) {
        proc_free(pf);
        return NULL;
    }

    f->type = FD_PROC;
    f->readable = 1;
    f->writable = 0;
    f->ref_cnt = 0;
    f->read = proc_read;
    f->write = NULL;
    f->inner = pf;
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

size_t fs_read_at(File *f, size_t offset, void *dst, size_t len)
{
    if (!f || !dst) return 0;

    if (f->type == FD_INODE) {
        if (!f->inner) return 0;
        OSInode *osino = (OSInode *)f->inner;
        if (!osino->inner.inode) return 0;
        return fs_inode_read_at(osino->inner.inode, offset, dst, len);
    }

    if (f->type == FD_EMBED) {
        if (!f->inner) return 0;
        EmbedFile *ef = (EmbedFile *)f->inner;
        if (!ef->data || offset >= ef->size) return 0;
        size_t remain = ef->size - offset;
        if (len > remain) len = remain;
        memcpy(dst, ef->data + offset, len);
        return len;
    }

    return 0;
}

int fs_fstat(File *f, KStat *st)
{
    if (!f || !st) {
        return -1;
    }

    memset(st, 0, sizeof(*st));

    if (f->type == FD_PROC) {
        ProcFile *pf = (ProcFile *)f->inner;
        if (!pf) return -1;
        st->st_mode = 0100000 | 0444; // S_IFREG | r--r--r--
        st->st_nlink = 1;
        st->st_size = (long)pf->size;
        st->st_blksize = 512;
        st->st_blocks = (pf->size + 511) / 512;
        return 0;
    }

    if (f->type == FD_PIPE) {
        Pipe *p = (Pipe *)f->inner;
        if (!p) return -1;

        uintptr_t idx = 0;
        if (p >= &s_pipe_pool[0] && p < &s_pipe_pool[MAX_FD]) {
            idx = (uintptr_t)(p - &s_pipe_pool[0]);
        } else {
            idx = (uintptr_t)p;
        }

        st->st_dev   = 0;
        st->st_ino   = 0x10000000ULL + (uint64_t)idx;
        st->st_mode  = 0010000 | 0666; // S_IFIFO | rw-rw-rw-
        st->st_nlink = 1;
        st->st_uid   = 0;
        st->st_gid   = 0;
        st->st_size  = 0;
        st->st_blksize = 512;
        st->st_blocks = 0;
        return 0;
    }

    if (f->type == FD_EMBED) {
        EmbedFile *ef = (EmbedFile *)f->inner;
        if (!ef) return -1;
        st->st_mode = 0100000 | 0444; // S_IFREG | r--r--r--
        st->st_nlink = 1;
        st->st_size = (long)ef->size;
        st->st_blksize = 512;
        st->st_blocks = (ef->size + 511) / 512;
        return 0;
    }

    if (f->type == FD_DIR) {
        FsInode *dinode = (FsInode *)f->inner;
        if (!dinode) return -1;

        uint32_t ino = 0;
        struct ext4_inode raw;
        int rc = ext4_raw_inode_fill(dinode->path, &ino, &raw);
        if (rc != 0) {
            return -1;
        }

        st->st_dev   = 0;
        st->st_ino   = ino;
        st->st_mode  = raw.mode;
        st->st_nlink = raw.links_count ? raw.links_count : 1;
        st->st_uid   = (uint32_t)raw.uid | ((uint32_t)raw.osd2.linux2.uid_high << 16);
        st->st_gid   = (uint32_t)raw.gid | ((uint32_t)raw.osd2.linux2.gid_high << 16);
        st->st_size  = 0;
        st->st_blksize = 512;
        st->st_blocks = 0;
        st->st_atime_sec = raw.access_time;
        st->st_mtime_sec = raw.modification_time;
        st->st_ctime_sec = raw.change_inode_time;
        return 0;
    }

    if (f->type != FD_INODE || !f->inner) {
        return -1;
    }
    OSInode *osino = (OSInode *)f->inner;
    if (!osino->inner.inode) return -1;

    uint32_t ino = 0;
    struct ext4_inode inode;
    int rc = ext4_raw_inode_fill(osino->inner.inode->path, &ino, &inode);
    if (rc != 0) {
        return -1;
    }

    // 基本字段
    st->st_dev   = 0;
    st->st_ino   = ino;
    st->st_mode  = inode.mode;
    st->st_nlink = inode.links_count ? inode.links_count : 1;
    st->st_uid   = (uint32_t)inode.uid | ((uint32_t)inode.osd2.linux2.uid_high << 16);
    st->st_gid   = (uint32_t)inode.gid | ((uint32_t)inode.osd2.linux2.gid_high << 16);
    // 获取 size：打开文件读取 fsize
    struct ext4_file file;
    memset(&file, 0, sizeof(file));
    rc = ext4_fopen(&file, osino->inner.inode->path, "r");
    if (rc == 0) {
        st->st_size = (long)ext4_fsize(&file);
        ext4_fclose(&file);
    } else {
        st->st_size = 0;
    }

    st->st_blksize = 512;
    st->st_blocks = (uint64_t)((st->st_size + 511) / 512);
    st->st_atime_sec = inode.access_time;
    st->st_mtime_sec = inode.modification_time;
    st->st_ctime_sec = inode.change_inode_time;

    return 0;
}

int64_t fs_lseek(File *f, int64_t offset, int whence)
{
    if (!f) return -EBADF;

    uint64_t end = 0;
    uint64_t cur = 0;

    if (f->type == FD_INODE) {
        OSInode *osino = (OSInode *)f->inner;
        if (!osino) return -EBADF;
        cur = (uint64_t)osino->inner.offset;

        if (whence == 2) {
            KStat st;
            if (fs_fstat(f, &st) < 0) return -EINVAL;
            if (st.st_size < 0) return -EINVAL;
            end = (uint64_t)st.st_size;
        }
    } else if (f->type == FD_PROC) {
        ProcFile *pf = (ProcFile *)f->inner;
        if (!pf) return -EBADF;
        cur = (uint64_t)pf->offset;
        end = (uint64_t)pf->size;
    } else if (f->type == FD_EMBED) {
        EmbedFile *ef = (EmbedFile *)f->inner;
        if (!ef) return -EBADF;
        cur = (uint64_t)ef->offset;
        end = (uint64_t)ef->size;
    } else {
        return -ESPIPE;
    }

    int64_t new_off = 0;
    if (whence == 0) {
        new_off = offset;
    } else if (whence == 1) {
        new_off = (int64_t)cur + offset;
    } else if (whence == 2) {
        new_off = (int64_t)end + offset;
    } else {
        return -EINVAL;
    }

    if (new_off < 0) {
        return -EINVAL;
    }

    if (f->type == FD_INODE) {
        OSInode *osino = (OSInode *)f->inner;
        osino->inner.offset = (size_t)new_off;
    } else if (f->type == FD_PROC) {
        ProcFile *pf = (ProcFile *)f->inner;
        pf->offset = (size_t)new_off;
    } else {
        EmbedFile *ef = (EmbedFile *)f->inner;
        ef->offset = (size_t)new_off;
    }

    return new_off;
}

int64_t fs_ftruncate(File *f, uint64_t size)
{
    if (!f) return -EBADF;
    if (f->type != FD_INODE || !f->inner) {
        return -EINVAL;
    }

    OSInode *osino = (OSInode *)f->inner;
    if (!osino || !osino->inner.inode) return -EBADF;

    struct ext4_file file;
    memset(&file, 0, sizeof(file));
    int rc = ext4_fopen(&file, osino->inner.inode->path, "r+");
    if (rc != 0) {
        return -EIO;
    }

    rc = ext4_ftruncate(&file, size);
    ext4_fclose(&file);
    if (rc != 0) {
        return -EIO;
    }

    if (osino->inner.offset > size) {
        osino->inner.offset = (size_t)size;
    }
    return 0;
}

int fs_file_get_path(File *f, char *buf, size_t cap)
{
    if (!f || !buf || cap == 0) {
        return -1;
    }
    buf[0] = '\0';

    if (f->type == FD_DIR) {
        FsInode *inode = (FsInode *)f->inner;
        if (!inode) return -1;
        size_t n = strnlen(inode->path, sizeof(inode->path));
        if (n + 1 > cap) return -1;
        memcpy(buf, inode->path, n + 1);
        return 0;
    }

    if (f->type == FD_INODE) {
        OSInode *osino = (OSInode *)f->inner;
        if (!osino || !osino->inner.inode) return -1;
        size_t n = strnlen(osino->inner.inode->path, sizeof(osino->inner.inode->path));
        if (n + 1 > cap) return -1;
        memcpy(buf, osino->inner.inode->path, n + 1);
        return 0;
    }

    return -1;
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

        int rc = copy_from_user(upt, buf, u_buf + written, chunk);
        if (rc < 0) return rc;

        // 让每次 write() 的输出尽量原子，避免多进程并发打印互相穿插（basic/pipe 用例会检查输出格式）
        const uint64_t SSTATUS_SIE = 1ULL << 1;
        uint64_t sstatus = r_sstatus();
        int intr_on = (sstatus & SSTATUS_SIE) != 0;
        if (intr_on) {
            w_sstatus(sstatus & ~SSTATUS_SIE);
        }
        for (size_t i = 0; i < chunk; i++) {
            sbi_console_putchar(buf[i]);
        }
        if (intr_on) {
            w_sstatus(sstatus);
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
 *                               PIPE
 *====================================================================*/

static long pipe_read(File *f, PageTable *upt, uintptr_t u_buf, size_t len)
{
    Pipe *p = (Pipe *)f->inner;
    if (!p || !p->read_open) return -1;
    if (len == 0) return 0;

    // 阻塞直到有数据或写端关闭
    while (p->count == 0 && p->write_open) {
        task_yield_current();
    }
    if (p->count == 0 && !p->write_open) {
        return 0;  // 写端关了且无数据 => EOF
    }

    size_t n = (len < p->count) ? len : p->count;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = p->buf[p->head];
        int rc = copy_to_user(upt, u_buf + i, &c, 1);
        if (rc < 0) {
            return rc;
        }
        p->head = (p->head + 1) % sizeof(p->buf);
        p->count--;
    }
    return (long)n;
}

static long pipe_write(File *f, PageTable *upt, uintptr_t u_buf, size_t len)
{
    Pipe *p = (Pipe *)f->inner;
    if (!p || !p->write_open) return -1;
    if (len == 0) return 0;

    size_t written = 0;
    while (written < len) {
        if (!p->read_open) {
            return -EPIPE; // 读端关闭，触发 EPIPE
        }
        // 等待缓冲区有空位
        while (p->count == sizeof(p->buf)) {
            task_yield_current();
            if (!p->read_open) return -EPIPE;
        }

        uint8_t c;
        int rc = copy_from_user(upt, &c, u_buf + written, 1);
        if (rc < 0) {
            return rc;
        }
        p->buf[p->tail] = c;
        p->tail = (p->tail + 1) % sizeof(p->buf);
        p->count++;
        written++;
    }
    return (long)written;
}

int pipe_create(File **out_rd, File **out_wr)
{
    if (!out_rd || !out_wr) return -1;

    Pipe *p = pipe_alloc();
    if (!p) return -1;

    File *fr = fs_file_alloc();
    File *fw = fs_file_alloc();
    if (!fr || !fw) {
        if (fr) fs_file_free(fr);
        if (fw) fs_file_free(fw);
        pipe_free(p);
        return -1;
    }

    fr->type = FD_PIPE;
    fr->readable = 1;
    fr->writable = 0;
    fr->ref_cnt = 0;
    fr->read = pipe_read;
    fr->write = NULL;
    fr->inner = p;

    fw->type = FD_PIPE;
    fw->readable = 0;
    fw->writable = 1;
    fw->ref_cnt = 0;
    fw->read = NULL;
    fw->write = pipe_write;
    fw->inner = p;

    *out_rd = fr;
    *out_wr = fw;
    return 0;
}

int pipe_create_duplex(File **out_rw)
{
    if (!out_rw) return -1;

    Pipe *p = pipe_alloc();
    if (!p) return -1;

    File *f = fs_file_alloc();
    if (!f) {
        pipe_free(p);
        return -1;
    }

    f->type = FD_PIPE;
    f->readable = 1;
    f->writable = 1;
    f->ref_cnt = 0;
    f->read = pipe_read;
    f->write = pipe_write;
    f->inner = p;

    *out_rw = f;
    return 0;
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

        if (f->ref_cnt <= 0) {
            fs_file_close(f);
        }
    }
}

// 关闭“当前进程”的一个 fd（供 sys_close 使用）
long sys_close_fd(int fd)
{
    Task *t = task_current();
    if (!t) return -EBADF;
    if (fd < 0 || fd >= MAX_FD) return -EBADF;

    File *f = t->fd_table[fd];
    if (!f) return -EBADF;

    t->fd_table[fd] = NULL;
    f->ref_cnt--;

    if (f->ref_cnt <= 0) {
        fs_file_close(f);
    }

    return 0;
}

void test_read_one_script(void)
{
    // 这里路径按测例盘的实际结构调整
    const char *path = "/glibc/basic_testcode.sh";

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
