// kernel/efs.h
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct FsInode {
    char path[128];
    // 仅用于目录：getdents64 的“下一项偏移”（与 ext4_dir.next_off 语义一致）
    uint64_t dir_next_off;
} FsInode;

// 初始化：挂载 virtio-blk 上的 ext4 文件系统为根
void efs_init_ramfs(void);

// 返回根目录 “inode”，这里先简化成一个占位对象
FsInode *efs_root_inode(void);

// 在 dir 目录下查找文件名 name
FsInode *fs_inode_find(FsInode *dir, const char *name);
FsInode *fs_dir_find(FsInode *dir, const char *name);

// 创建 / 清空（暂时只读，可以直接返回 NULL / 不做事）
FsInode *fs_inode_create(FsInode *dir, const char *name);
void fs_inode_clear(FsInode *inode);
void fs_inode_release(FsInode *inode);

// 读写文件内容（offset + len），写我们先可以返回 0 / -1
size_t fs_inode_read_at(FsInode *inode, size_t offset, void *dst, size_t len);
size_t fs_inode_write_at(FsInode *inode, size_t offset,
                         const void *src, size_t len);

// 对 ext4 而言可以先不实现 / 空实现
void efs_list_root(void);
void fs_inject_apps(void);
