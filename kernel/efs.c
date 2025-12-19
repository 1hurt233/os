// kernel/efs.c
#include "efs.h"
#include "virtio_blk.h"
#include "sbi.h"
#include "string.h"
#include "task.h"   // MAX_FD

#include <stdint.h>
#include <stddef.h>

// === 引入 lwext4 头文件 ===
#include "ext4.h"
#include "ext4_debug.h"
#include "ext4_misc.h"

static FsInode s_root_inode;

static void ext4_debug_dump_superblock(void)
{
    uint8_t sb_buf[1024] __attribute__((aligned(64)));
    int io_rc = virtio_blk_read(2, sb_buf, 2); // ext4 superblock @ offset 1024
    if (io_rc != 0) {
        k_puts("[ext4] read superblock failed\r\n");
        return;
    }

    const struct ext4_sblock *sb = (const struct ext4_sblock *)sb_buf;
    uint16_t magic = ext4_get16(sb, magic);
    uint32_t fcom = ext4_get32(sb, features_compatible);
    uint32_t finc = ext4_get32(sb, features_incompatible);
    uint32_t fro = ext4_get32(sb, features_read_only);
    uint32_t log_bs = ext4_get32(sb, log_block_size);
    uint16_t inode_size = ext4_get16(sb, inode_size);
    uint16_t desc_size = ext4_get16(sb, desc_size);
    uint16_t state = ext4_get16(sb, state);

    uintptr_t block_size = 1024UL;
    if (log_bs < 10) {
        block_size <<= log_bs;
    } else {
        block_size = 0;
    }

    k_puts("[ext4] superblock\r\n");
    k_puts("  magic="); k_puthex(magic);
    k_puts(" state="); k_puthex(state);
    k_puts(" block_size="); k_puthex(block_size);
    k_puts(" inode_size="); k_puthex(inode_size);
    k_puts(" desc_size="); k_puthex(desc_size);
    k_puts("\r\n");

    k_puts("  f_compat="); k_puthex(fcom);
    k_puts(" f_incompat="); k_puthex(finc);
    k_puts(" f_ro_compat="); k_puthex(fro);
    k_puts("\r\n");

    uint32_t sup_fcom = (uint32_t)CONFIG_SUPPORTED_FCOM;
    uint32_t sup_finc = (uint32_t)CONFIG_SUPPORTED_FINCOM | (uint32_t)EXT_FINCOM_IGNORED;
    uint32_t sup_fro = (uint32_t)CONFIG_SUPPORTED_FRO_COM;
    uint32_t unsup_fcom = fcom & ~sup_fcom;
    uint32_t unsup_finc = finc & ~sup_finc;
    uint32_t unsup_fro = fro & ~sup_fro;

    k_puts("  supported: f_compat="); k_puthex(sup_fcom);
    k_puts(" f_incompat="); k_puthex(sup_finc);
    k_puts(" f_ro_compat="); k_puthex(sup_fro);
    k_puts("\r\n");

    k_puts("  unsupported: f_compat="); k_puthex(unsup_fcom);
    k_puts(" f_incompat="); k_puthex(unsup_finc);
    k_puts(" f_ro_compat="); k_puthex(unsup_fro);
    k_puts("\r\n");
}

// FsInode 静态池：最多同时持有 MAX_FD 个路径对象（与 fs.c 的文件池规模保持一致）
static FsInode s_inode_pool[MAX_FD];
static uint8_t s_inode_used[MAX_FD];

static FsInode *inode_alloc(void)
{
    for (int i = 0; i < MAX_FD; i++) {
        if (!s_inode_used[i]) {
            s_inode_used[i] = 1;
            memset(&s_inode_pool[i], 0, sizeof(s_inode_pool[i]));
            return &s_inode_pool[i];
        }
    }
    return NULL;
}

static void inode_free(FsInode *inode)
{
    if (!inode || inode == &s_root_inode) {
        return;
    }
    for (int i = 0; i < MAX_FD; i++) {
        if (&s_inode_pool[i] == inode) {
            s_inode_used[i] = 0;
            memset(&s_inode_pool[i], 0, sizeof(s_inode_pool[i]));
            return;
        }
    }
}

static int make_path(char *out, size_t out_cap, const FsInode *dir, const char *name)
{
    if (!out || out_cap == 0 || !dir || !name) {
        return -1;
    }

    // 绝对路径：直接使用
    if (name[0] == '/') {
        size_t nlen = strlen(name);
        if (nlen >= out_cap) {
            return -1;
        }
        memcpy(out, name, nlen + 1);
        return 0;
    }

    // 相对路径：dir.path + "/" + name
    size_t dlen = strnlen(dir->path, sizeof(dir->path));
    size_t nlen = strlen(name);

    // 最坏情况：dir + "/" + name + "\0"
    if (dlen + 1 + nlen + 1 > out_cap) {
        return -1;
    }

    memcpy(out, dir->path, dlen);
    if (dlen == 0 || out[dlen - 1] != '/') {
        out[dlen++] = '/';
    }
    memcpy(out + dlen, name, nlen + 1);
    return 0;
}

// ext4 相关全局：块设备 + mountpoint 名字
static struct ext4_blockdev g_blockdev;
static char g_dev_name[]   = "sd0";
static char g_mount_point[] = "/";

// 物理扇区大小 512
#define PH_BLOCK_SIZE 512
// 假设磁盘大小 2GB (4*1024*1024 扇区) - QEMU default is often larger, but let's be safe
// offset 0x555c2000 is approx 1.3GB. My 1GB limit (2*1024*1024) was too small!
// 0x40000000 = 1073741824 (1GB).
// 0x555c2000 = 1432166400 (1.33GB).
#define PH_BLOCK_COUNT (8 * 1024 * 1024)

// === Heap for lwext4 ===
// lwext4 会频繁 ext4_malloc/ext4_free，如果 free 是 no-op 会很快 OOM。
#define HEAP_SIZE (8 * 1024 * 1024)
static uint8_t g_heap[HEAP_SIZE];

typedef struct HeapBlk {
    size_t size;            // includes header
    struct HeapBlk *next;
    int free;
    int _pad;
} HeapBlk;

static HeapBlk *g_heap_head;

static void heap_init(void)
{
    if (g_heap_head) return;
    g_heap_head = (HeapBlk *)g_heap;
    g_heap_head->size = HEAP_SIZE;
    g_heap_head->next = NULL;
    g_heap_head->free = 1;
    g_heap_head->_pad = 0;
}

static size_t align8(size_t x)
{
    return (x + 7) & ~(size_t)7;
}

void *ext4_user_malloc(size_t size)
{
    heap_init();

    if (size == 0) return NULL;
    size = align8(size);
    size_t need = align8(sizeof(HeapBlk)) + size;

    for (HeapBlk *b = g_heap_head; b; b = b->next) {
        if (!b->free || b->size < need) continue;

        // Split if large enough
        size_t remain = b->size - need;
        if (remain >= align8(sizeof(HeapBlk)) + 8) {
            HeapBlk *nb = (HeapBlk *)((uint8_t *)b + need);
            nb->size = remain;
            nb->next = b->next;
            nb->free = 1;
            nb->_pad = 0;

            b->size = need;
            b->next = nb;
        }

        b->free = 0;
        return (uint8_t *)b + align8(sizeof(HeapBlk));
    }

    k_puts("ext4_malloc: OOM\r\n");
    return NULL;
}

void *ext4_user_calloc(size_t n, size_t size)
{
    size_t total = n * size;
    void *ptr = ext4_user_malloc(total);
    if (ptr) memset(ptr, 0, total);
    return ptr;
}

void ext4_user_free(void *addr)
{
    if (!addr) return;
    heap_init();

    HeapBlk *b = (HeapBlk *)((uint8_t *)addr - align8(sizeof(HeapBlk)));
    b->free = 1;

    // Coalesce forward
    if (b->next && b->next->free) {
        b->size += b->next->size;
        b->next = b->next->next;
    }

    // Coalesce backward
    for (HeapBlk *p = g_heap_head; p && p->next; p = p->next) {
        if (p->next == b && p->free) {
            p->size += b->size;
            p->next = b->next;
            break;
        }
    }
}
// ==============================

static int ext4_dev_open(struct ext4_blockdev *bdev)
{
    (void)bdev;
    return 0;
}

static int ext4_dev_close(struct ext4_blockdev *bdev)
{
    (void)bdev;
    return 0;
}

static int ext4_block_read(struct ext4_blockdev *bdev, void *buf,
                           uint64_t blk_id, uint32_t blk_cnt)
{
    return virtio_blk_read(blk_id, buf, blk_cnt) == 0 ? 0 : EIO;
}

static int ext4_block_write(struct ext4_blockdev *bdev, const void *buf,
                            uint64_t blk_id, uint32_t blk_cnt)
{
    return virtio_blk_write(blk_id, buf, blk_cnt) == 0 ? 0 : EIO;
}

static uint8_t g_ph_bbuf[PH_BLOCK_SIZE] __attribute__((aligned(64)));

static struct ext4_blockdev_iface g_bdif = {
    .open = ext4_dev_open,
    .bread = ext4_block_read,
    .bwrite = ext4_block_write,
    .close = ext4_dev_close,
    .ph_bsize = PH_BLOCK_SIZE,
    .ph_bcnt = PH_BLOCK_COUNT,
    .ph_bbuf = g_ph_bbuf,
};

void efs_init_ramfs(void)
{
    // Enable all debug
    ext4_dmask_set(DEBUG_ALL);

    // 1. 初始化 virtio-blk
    virtio_blk_init();

    // 2. 初始化 lwext4 的 blockdev 结构
    memset(&g_blockdev, 0, sizeof(g_blockdev));
    g_blockdev.bdif = &g_bdif;
    g_blockdev.part_offset = 0;
    g_blockdev.part_size = (uint64_t)PH_BLOCK_COUNT * PH_BLOCK_SIZE;
    
    // Hack: Manually set refctr to 1 because we don't call ext4_block_init
    // or if we do, it checks open/close/bread/bwrite
    g_bdif.ph_refctr = 1; 

    // 注册 block device
    int rc = ext4_device_register(&g_blockdev, g_dev_name);
    if (rc != 0) {
        k_puts("ext4_device_register failed\r\n");
        return;
    }

    // 3. 挂载为根文件系统
    rc = ext4_mount(g_dev_name, g_mount_point, false);
    if (rc != 0) {
        k_puts("ext4 mount failed rc=");
        k_puthex((uintptr_t)rc);
        k_puts("\r\n");

        virtio_blk_dump_regs();
        ext4_debug_dump_superblock();
    } else {
        k_puts("ext4 mount ok\r\n");

        // LTP/libc frequently assumes /tmp exists (e.g. mkdtemp("/tmp/LTP_...")).
        // Ensure it exists on boot so tests don't TBROK with ENOENT.
        int rc2 = ext4_dir_mk("/tmp");
        if (rc2 == 0 || rc2 == EEXIST) {
            (void)ext4_mode_set("/tmp", 01777);
            (void)ext4_owner_set("/tmp", 0, 0);
        }
    }

    // 4. 初始化根 FsInode（根目录）
    memset(&s_root_inode, 0, sizeof(s_root_inode));
    s_root_inode.path[0] = '/';
    s_root_inode.path[1] = '\0';
}

FsInode *efs_root_inode(void)
{
    return &s_root_inode;
}

// 把 dir + name 拼成一个新的绝对路径
FsInode *fs_inode_find(FsInode *dir, const char *name)
{
    if (!dir || !name) return NULL;

    FsInode *inode = inode_alloc();
    if (!inode) return NULL;

    if (make_path(inode->path, sizeof(inode->path), dir, name) < 0) {
        inode_free(inode);
        return NULL;
    }

    // 只把“能当普通文件打开”的路径当作文件存在
    struct ext4_file file;
    memset(&file, 0, sizeof(file));
    int rc = ext4_fopen(&file, inode->path, "r");
    if (rc != 0) {
        inode_free(inode);
        return NULL;
    }
    ext4_fclose(&file);
    return inode;
}

FsInode *fs_dir_find(FsInode *dir, const char *name)
{
    if (!dir || !name) return NULL;

    FsInode *inode = inode_alloc();
    if (!inode) return NULL;

    if (make_path(inode->path, sizeof(inode->path), dir, name) < 0) {
        inode_free(inode);
        return NULL;
    }

    ext4_dir d;
    int rc = ext4_dir_open(&d, inode->path);
    if (rc != 0) {
        inode_free(inode);
        return NULL;
    }
    ext4_dir_close(&d);
    return inode;
}

FsInode *fs_inode_create(FsInode *dir, const char *name)
{
    if (!dir || !name) return NULL;

    FsInode *inode = inode_alloc();
    if (!inode) return NULL;

    if (make_path(inode->path, sizeof(inode->path), dir, name) < 0) {
        inode_free(inode);
        return NULL;
    }

    struct ext4_file file;
    memset(&file, 0, sizeof(file));
    // "w" 会创建新文件，或清空已存在的文件
    int rc = ext4_fopen(&file, inode->path, "w");
    if (rc != 0) {
        inode_free(inode);
        return NULL;
    }
    ext4_fclose(&file);
    return inode;
}

void fs_inode_clear(FsInode *inode)
{
    if (!inode || inode == &s_root_inode) return;

    struct ext4_file file;
    memset(&file, 0, sizeof(file));
    // truncate：用 "w" 打开并立即关闭
    int rc = ext4_fopen(&file, inode->path, "w");
    if (rc == 0) {
        ext4_fclose(&file);
    }
}

void fs_inode_release(FsInode *inode)
{
    inode_free(inode);
}

size_t fs_inode_read_at(FsInode *inode, size_t offset, void *dst, size_t len)
{
    if (!inode || !dst) return 0;

    // 这里按“每次读取都重新 open → seek → read → close”的思路实现，
    // 虽然简单但避免维护文件句柄状态：适合小文件或低频访问场景。
    struct ext4_file file;
    memset(&file, 0, sizeof(file));

    // 1) 打开 inode 对应路径
    int rc = ext4_fopen(&file, inode->path, "r");
    if (rc != 0) {
        k_puts("ext4_fopen failed: "); k_puts(inode->path); k_puts("\r\n");
        return 0;
    }

    uint64_t fsize = ext4_fsize(&file);
    // k_puts("file size: "); k_puthex(fsize); k_puts("\r\n");

    // 2) 移动到指定偏移；ext4_fseek 内部维护 file 的 offset
    rc = ext4_fseek(&file, (long)offset, SEEK_SET);
    if (rc != 0) {
        k_puts("ext4_fseek failed\r\n");
        ext4_fclose(&file);
        return 0;
    }

    size_t total = 0;
    uint8_t *p = (uint8_t *)dst;
    size_t rcnt = 0;
    
    // k_puts("ext4_fread call: dst="); k_puthex((uintptr_t)dst); 
    // k_puts(" len="); k_puthex(len); k_puts("\r\n");

    // 3) 读取 len 字节（或遇 EOF 结束），实际读到的字节数返回在 rcnt
    rc = ext4_fread(&file, p, len, &rcnt);
    if (rc != 0) {
        k_puts("ext4_fread failed rc=");
        char hex[16]; int i=0; int v=rc;
        if(v<0) v=-v;
        if(v==0) hex[i++]='0';
        else {
            while(v>0){ int d=v%16; hex[i++]=(d<10)?('0'+d):('a'+d-10); v/=16; }
        }
        while(i>0) { char c=hex[--i]; char s[2]={c,0}; k_puts(s); }
        k_puts("\r\n");
    }

    total = rcnt;

    // 4) 关闭文件并返回读取到的字节数
    ext4_fclose(&file);
    return total;
}

size_t fs_inode_write_at(FsInode *inode, size_t offset,
                         const void *src, size_t len)
{
    if (!inode || !src) return 0;

    struct ext4_file file;
    memset(&file, 0, sizeof(file));

    // 优先尝试 r+，失败再尝试 w+（可创建）
    int rc = ext4_fopen(&file, inode->path, "r+");
    if (rc != 0) {
        rc = ext4_fopen(&file, inode->path, "w+");
        if (rc != 0) {
            return 0;
        }
    }

    rc = ext4_fseek(&file, (long)offset, SEEK_SET);
    if (rc != 0) {
        ext4_fclose(&file);
        return 0;
    }

    size_t wcnt = 0;
    rc = ext4_fwrite(&file, src, len, &wcnt);
    ext4_fclose(&file);
    if (rc != 0) return 0;
    return wcnt;
}

void efs_list_dir(const char *path)
{
    ext4_dir dir;
    const ext4_direntry *de;
    
    k_puts("ls "); k_puts(path); k_puts(":\r\n");
    int rc = ext4_dir_open(&dir, path);
    if (rc != 0) {
        k_puts("dir open failed\r\n");
        return;
    }

    while ((de = ext4_dir_entry_next(&dir)) != NULL) {
        k_puts("  ");
        k_puts((const char *)de->name);
        if (de->inode_type == EXT4_DE_DIR) k_puts("/");
        else if (de->inode_type == EXT4_DE_SYMLINK) k_puts("@"); // symlink
        k_puts("\r\n");
    }
    ext4_dir_close(&dir);
}

void efs_list_root(void)
{
    efs_list_dir("/");
    efs_list_dir("/glibc/basic");
}
