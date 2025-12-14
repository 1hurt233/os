// kernel/virtio_blk.h
#pragma once
#include <stdint.h>
#include <stddef.h>

#define VIRTIO_BLK_SECTOR_SIZE 512

//发现并初始化 virtio-mmio 的块设备，完成特性协商、建队列（virtqueue）。
void virtio_blk_init(void);

// 读 count 个扇区（每扇区 512B），从 sector 开始
// buf 必须至少有 count * 512 字节。
// 返回 0 成功，<0 失败。
int virtio_blk_read(uint64_t sector, void *buf, uint32_t count);

// 写 count 个扇区
int virtio_blk_write(uint64_t sector, const void *buf, uint32_t count);

// 打印 virtio-mmio 寄存器/队列状态（用于排查评测环境挂载失败）
void virtio_blk_dump_regs(void);

