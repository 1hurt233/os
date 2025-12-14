// kernel/virtio_blk.c
#include "virtio_blk.h"
#include "sbi.h"
#include "string.h"
#include <stdint.h>
#include <stddef.h>

// QEMU RISC-V "virt" 机器上，第一个 virtio-mmio 设备基地址
#define VIRTIO0_BASE 0x10001000UL

// legacy VirtIO MMIO 寄存器

//MagicValue 固定 0x74726976 ('virt')
#define VIRTIO_MMIO_MAGIC_VALUE       0x000
//Version 2（MMIO）
#define VIRTIO_MMIO_VERSION           0x004
#define VIRTIO_MMIO_DEVICE_ID         0x008
#define VIRTIO_MMIO_VENDOR_ID         0x00c
#define VIRTIO_MMIO_HOST_FEATURES     0x010
#define VIRTIO_MMIO_HOST_FEATURES_SEL 0x014
#define VIRTIO_MMIO_GUEST_FEATURES    0x020
#define VIRTIO_MMIO_GUEST_FEATURES_SEL 0x024
#define VIRTIO_MMIO_GUEST_PAGE_SIZE   0x028
#define VIRTIO_MMIO_QUEUE_SEL         0x030
#define VIRTIO_MMIO_QUEUE_NUM_MAX     0x034
#define VIRTIO_MMIO_QUEUE_NUM         0x038
#define VIRTIO_MMIO_QUEUE_ALIGN       0x03c
#define VIRTIO_MMIO_QUEUE_PFN         0x040
#define VIRTIO_MMIO_QUEUE_NOTIFY      0x050
#define VIRTIO_MMIO_INTERRUPT_STATUS  0x060
#define VIRTIO_MMIO_INTERRUPT_ACK     0x064
#define VIRTIO_MMIO_STATUS            0x070

// status 位
#define VIRTIO_STATUS_ACKNOWLEDGE 1
#define VIRTIO_STATUS_DRIVER      2
#define VIRTIO_STATUS_DRIVER_OK   4
#define VIRTIO_STATUS_FEATURES_OK 8

#define VIRTIO_DEV_ID_BLOCK 2

#define QUEUE_SIZE 8
#define PAGE_SIZE  4096

#define VRING_DESC_F_NEXT   1
#define VRING_DESC_F_WRITE  2

static inline uint32_t mmio_read32(uint32_t off)
{
    volatile uint32_t *ptr = (volatile uint32_t *)(VIRTIO0_BASE + off);
    return *ptr;
}

static inline void mmio_write32(uint32_t off, uint32_t val)
{
    volatile uint32_t *ptr = (volatile uint32_t *)(VIRTIO0_BASE + off);
    *ptr = val;
}

// virtqueue 结构（split queue）
struct virtq_desc {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} __attribute__((packed));

struct virtq_avail {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[QUEUE_SIZE];
} __attribute__((packed));

struct virtq_used_elem {
    uint32_t id;
    uint32_t len;
} __attribute__((packed));

struct virtq_used {
    uint16_t flags;
    uint16_t idx;
    struct virtq_used_elem ring[QUEUE_SIZE];
} __attribute__((packed));

// Standard Layout with Align=4096
struct virtq {
    struct virtq_desc desc[QUEUE_SIZE]; // 16 * 8 = 128
    struct virtq_avail avail;           // 2 + 2 + 16 = 20
    uint8_t pad[4096 - 148];            // Padding to 4096
    struct virtq_used used;             // Aligned to 4096
} __attribute__((packed, aligned(PAGE_SIZE)));

static struct {
    struct virtq vq;
    uint8_t  free[QUEUE_SIZE];
    uint16_t num_free;
    struct virtio_blk_req {
        uint32_t type;
        uint32_t reserved;
        uint64_t sector;
    } req[QUEUE_SIZE];
    uint8_t status[QUEUE_SIZE];
} g_disk; // No need for extra align attribute if virtq is aligned

static int alloc_desc(void)
{
    if (g_disk.num_free == 0)
        return -1;
    for (int i = 0; i < QUEUE_SIZE; i++) {
        if (g_disk.free[i]) {
            g_disk.free[i] = 0;
            g_disk.num_free--;
            return i;
        }
    }
    return -1;
}

static void free_desc(int i)
{
    g_disk.vq.desc[i].addr = 0;
    g_disk.vq.desc[i].len = 0;
    g_disk.vq.desc[i].flags = 0;
    g_disk.vq.desc[i].next = 0;
    g_disk.free[i] = 1;
    g_disk.num_free++;
}

static int alloc3(int idx[3])
{
    for (int i = 0; i < 3; i++) {
        idx[i] = alloc_desc();
        if (idx[i] < 0) {
            for (int j = 0; j < i; j++) free_desc(idx[j]);
            return -1;
        }
    }
    return 0;
}


void virtio_blk_init(void)
{
    memset(&g_disk, 0, sizeof(g_disk));

    uint32_t magic = mmio_read32(VIRTIO_MMIO_MAGIC_VALUE);
    uint32_t ver   = mmio_read32(VIRTIO_MMIO_VERSION);
    uint32_t devid = mmio_read32(VIRTIO_MMIO_DEVICE_ID);

    if (magic != 0x74726976 || devid != VIRTIO_DEV_ID_BLOCK) {
        k_puts("virtio-blk: not found\r\n");
        return;
    }

    k_puts("virtio-blk: found\r\n");

    mmio_write32(VIRTIO_MMIO_STATUS, 0);
    mmio_write32(VIRTIO_MMIO_STATUS,
                 VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);

    mmio_write32(VIRTIO_MMIO_GUEST_FEATURES_SEL, 0);
    mmio_write32(VIRTIO_MMIO_GUEST_FEATURES, 0);

    mmio_write32(VIRTIO_MMIO_GUEST_PAGE_SIZE, PAGE_SIZE);

    mmio_write32(VIRTIO_MMIO_QUEUE_SEL, 0);
    mmio_write32(VIRTIO_MMIO_QUEUE_NUM, QUEUE_SIZE);
    mmio_write32(VIRTIO_MMIO_QUEUE_ALIGN, PAGE_SIZE); // Standard 4096

    uintptr_t paddr = (uintptr_t)&g_disk.vq;
    mmio_write32(VIRTIO_MMIO_QUEUE_PFN, (uint32_t)(paddr / PAGE_SIZE));

    for (int i = 0; i < QUEUE_SIZE; i++) {
        g_disk.free[i] = 1;
    }
    g_disk.num_free = QUEUE_SIZE;

    uint32_t status = mmio_read32(VIRTIO_MMIO_STATUS);
    status |= VIRTIO_STATUS_DRIVER_OK;
    mmio_write32(VIRTIO_MMIO_STATUS, status);

    k_puts("virtio-blk: initialized\r\n");
}

static int virtio_blk_rw(uint64_t sector, void *buf, uint32_t count, int write)
{
    int idx[3];
    if (alloc3(idx) < 0) {
        return -1;
    }
    int head = idx[0];

    struct virtio_blk_req *req = &g_disk.req[head];
    req->type = write ? 1 : 0;
    req->reserved = 0;
    req->sector = sector;

    // desc[0] - Header
    g_disk.vq.desc[idx[0]].addr  = (uint64_t)(uintptr_t)req;
    g_disk.vq.desc[idx[0]].len   = sizeof(*req);
    g_disk.vq.desc[idx[0]].flags = VRING_DESC_F_NEXT;
    g_disk.vq.desc[idx[0]].next  = idx[1];

    // desc[1] - Buffer
    g_disk.vq.desc[idx[1]].addr  = (uint64_t)(uintptr_t)buf;
    g_disk.vq.desc[idx[1]].len   = count * 512;
    g_disk.vq.desc[idx[1]].flags = VRING_DESC_F_NEXT;
    if (!write) {
        g_disk.vq.desc[idx[1]].flags |= VRING_DESC_F_WRITE;
    }
    g_disk.vq.desc[idx[1]].next  = idx[2];

    // desc[2] - Status
    g_disk.status[head] = 0xff;
    g_disk.vq.desc[idx[2]].addr  = (uint64_t)(uintptr_t)&g_disk.status[head];
    g_disk.vq.desc[idx[2]].len   = 1;
    g_disk.vq.desc[idx[2]].flags = VRING_DESC_F_WRITE;
    g_disk.vq.desc[idx[2]].next  = 0;

    __sync_synchronize();

    uint16_t aidx = g_disk.vq.avail.idx;
    g_disk.vq.avail.ring[aidx % QUEUE_SIZE] = head;
    
    __sync_synchronize();
    g_disk.vq.avail.idx = aidx + 1;

    __sync_synchronize();
    mmio_write32(VIRTIO_MMIO_QUEUE_NOTIFY, 0);

    volatile uint16_t *p_used_idx = &g_disk.vq.used.idx;
    uint16_t last_idx = *p_used_idx;
    
    long loops = 0;
    for (;;) {
        // __sync_synchronize(); 
        if (*p_used_idx != last_idx) {
            int ok = (g_disk.status[head] == 0);
            free_desc(idx[0]);
            free_desc(idx[1]);
            free_desc(idx[2]);
            return ok ? 0 : -1;
        }
        
        loops++;
        if (loops > 10000000) {
            k_puts("virtio_blk: timeout\r\n");
            return -1;
        }
    }
}

int virtio_blk_read(uint64_t sector, void *buf, uint32_t count)
{
    return virtio_blk_rw(sector, buf, count, 0);
}

int virtio_blk_write(uint64_t sector, const void *buf, uint32_t count)
{
    return virtio_blk_rw(sector, (void *)buf, count, 1);
}
