// kernel/efs.c
#include "efs.h"
#include "virtio_blk.h"
#include "sbi.h"
#include "string.h"

#include <stdint.h>
#include <stddef.h>

// === 引入 lwext4 头文件 ===
#include "ext4.h"
#include "ext4_debug.h"

// 我们先把 FsInode 简化成 “一条绝对路径”
struct FsInode {
    char path[128];
};

static struct FsInode s_root_inode;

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

// === Simple Heap for lwext4 ===
#define HEAP_SIZE (2 * 1024 * 1024)
static uint8_t g_heap[HEAP_SIZE];
static size_t g_heap_pos = 0;

void *ext4_user_malloc(size_t size)
{
    // simple bump allocator, aligned to 8 bytes
    size = (size + 7) & ~7;
    if (g_heap_pos + size > HEAP_SIZE) {
        k_puts("ext4_malloc: OOM\r\n");
        return NULL;
    }
    void *ptr = &g_heap[g_heap_pos];
    g_heap_pos += size;
    return ptr;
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
    (void)addr;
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
        k_puts("ext4 mount failed\r\n");
    } else {
        k_puts("ext4 mount ok\r\n");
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
    static struct FsInode tmp;

    if (!dir || !name) return NULL;

    // 简单处理：如果 name 以 '/' 开头，当作绝对路径
    if (name[0] == '/') {
        strncpy(tmp.path, name, sizeof(tmp.path) - 1);
        tmp.path[sizeof(tmp.path) - 1] = '\0';
    } else {
        // dir.path + "/" + name
        size_t len = strnlen(dir->path, sizeof(dir->path));
        // 检查 path 长度是否溢出 (包括 '/' 和 '\0')
        if (len + 1 + strlen(name) >= sizeof(tmp.path)) {
            return NULL;
        }
        
        memcpy(tmp.path, dir->path, len);
        
        // 如果 dir 不以 / 结尾，加 /
        if (len > 0 && tmp.path[len - 1] != '/') {
            tmp.path[len++] = '/';
        } else if (len == 0) {
             tmp.path[len++] = '/';
        }
        
        strcpy(&tmp.path[len], name);
    }

    // 这里不真正访问 ext4，只是构造路径；
    // 真正 open 时再由上层 fs.c 调用 ext4_fopen 进行验证。
    return &tmp;
}

FsInode *fs_inode_create(FsInode *dir, const char *name)
{
    (void)dir; (void)name;
    return NULL;
}

void fs_inode_clear(FsInode *inode)
{
    (void)inode;
}

void fs_inode_release(FsInode *inode)
{
    (void)inode;
}

size_t fs_inode_read_at(FsInode *inode, size_t offset, void *dst, size_t len)
{
    if (!inode || !dst) return 0;

    struct ext4_file file;
    memset(&file, 0, sizeof(file));

    int rc = ext4_fopen(&file, inode->path, "r");
    if (rc != 0) {
        k_puts("ext4_fopen failed: "); k_puts(inode->path); k_puts("\r\n");
        return 0;
    }

    uint64_t fsize = ext4_fsize(&file);
    // k_puts("file size: "); k_puthex(fsize); k_puts("\r\n");

    // 移动到 offset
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

    ext4_fclose(&file);
    return total;
}

size_t fs_inode_write_at(FsInode *inode, size_t offset,
                         const void *src, size_t len)
{
    (void)inode; (void)offset; (void)src; (void)len;
    return 0;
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
    efs_list_dir("/musl/basic");
}
