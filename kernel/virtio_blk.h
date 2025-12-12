// kernel/virtio_blk.h
#pragma once
#include <stdint.h>
#include <stddef.h>

#define VIRTIO_BLK_SECTOR_SIZE 512

void virtio_blk_init(void);

// 读 count 个扇区（每扇区 512B），从 sector 开始
// buf 必须至少有 count * 512 字节。
// 返回 0 成功，<0 失败。
int virtio_blk_read(uint64_t sector, void *buf, uint32_t count);

// 写 count 个扇区
int virtio_blk_write(uint64_t sector, const void *buf, uint32_t count);


