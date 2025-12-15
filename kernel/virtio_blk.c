// kernel/virtio_blk.c
#include "virtio_blk.h"
#include "sbi.h"
#include "csr.h"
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
#define VIRTIO_MMIO_HOST_FEATURES     0x010   // DeviceFeatures
#define VIRTIO_MMIO_HOST_FEATURES_SEL 0x014   // DeviceFeaturesSel
#define VIRTIO_MMIO_GUEST_FEATURES    0x020   // DriverFeatures
#define VIRTIO_MMIO_GUEST_FEATURES_SEL 0x024  // DriverFeaturesSel
#define VIRTIO_MMIO_GUEST_PAGE_SIZE   0x028   // legacy only
#define VIRTIO_MMIO_QUEUE_SEL         0x030
#define VIRTIO_MMIO_QUEUE_NUM_MAX     0x034
#define VIRTIO_MMIO_QUEUE_NUM         0x038
#define VIRTIO_MMIO_QUEUE_ALIGN       0x03c   // legacy only
#define VIRTIO_MMIO_QUEUE_PFN         0x040   // legacy only
#define VIRTIO_MMIO_QUEUE_READY       0x044   // modern only
#define VIRTIO_MMIO_QUEUE_NOTIFY      0x050
#define VIRTIO_MMIO_INTERRUPT_STATUS  0x060
#define VIRTIO_MMIO_INTERRUPT_ACK     0x064
#define VIRTIO_MMIO_STATUS            0x070
// modern only: queue addresses
#define VIRTIO_MMIO_QUEUE_DESC_LOW    0x080
#define VIRTIO_MMIO_QUEUE_DESC_HIGH   0x084
#define VIRTIO_MMIO_QUEUE_DRIVER_LOW  0x090
#define VIRTIO_MMIO_QUEUE_DRIVER_HIGH 0x094
#define VIRTIO_MMIO_QUEUE_DEVICE_LOW  0x0a0
#define VIRTIO_MMIO_QUEUE_DEVICE_HIGH 0x0a4

// status 位
#define VIRTIO_STATUS_ACKNOWLEDGE 1
#define VIRTIO_STATUS_DRIVER      2
#define VIRTIO_STATUS_DRIVER_OK   4
#define VIRTIO_STATUS_FEATURES_OK 8
#define VIRTIO_STATUS_FAILED      128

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

static inline void mmio_write64(uint32_t off_low, uint64_t val)
{
    mmio_write32(off_low, (uint32_t)(val & 0xffffffffu));
    mmio_write32(off_low + 4, (uint32_t)(val >> 32));
}

static inline uint64_t mmio_read64(uint32_t off_low)
{
    uint64_t lo = mmio_read32(off_low);
    uint64_t hi = mmio_read32(off_low + 4);
    return lo | (hi << 32);
}

static inline uint64_t mmio_read_features64(void)
{
    mmio_write32(VIRTIO_MMIO_HOST_FEATURES_SEL, 0);
    uint64_t lo = mmio_read32(VIRTIO_MMIO_HOST_FEATURES);
    mmio_write32(VIRTIO_MMIO_HOST_FEATURES_SEL, 1);
    uint64_t hi = mmio_read32(VIRTIO_MMIO_HOST_FEATURES);
    return lo | (hi << 32);
}

static inline uint64_t mmio_read_driver_features64(void)
{
    mmio_write32(VIRTIO_MMIO_GUEST_FEATURES_SEL, 0);
    uint64_t lo = mmio_read32(VIRTIO_MMIO_GUEST_FEATURES);
    mmio_write32(VIRTIO_MMIO_GUEST_FEATURES_SEL, 1);
    uint64_t hi = mmio_read32(VIRTIO_MMIO_GUEST_FEATURES);
    return lo | (hi << 32);
}

static inline void mmio_write_features64(uint64_t features)
{
    mmio_write32(VIRTIO_MMIO_GUEST_FEATURES_SEL, 0);
    mmio_write32(VIRTIO_MMIO_GUEST_FEATURES, (uint32_t)(features & 0xffffffffu));
    mmio_write32(VIRTIO_MMIO_GUEST_FEATURES_SEL, 1);
    mmio_write32(VIRTIO_MMIO_GUEST_FEATURES, (uint32_t)(features >> 32));
}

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

    // 版本 1: legacy virtio-mmio
    // 版本 2: modern virtio-mmio（virtio 1.0）
    if (ver == 2) {
        uint64_t dev_features = mmio_read_features64();
        uint64_t driver_features = 0;
        // modern 设备必须协商 VIRTIO_F_VERSION_1 (bit 32)
        const uint64_t VIRTIO_F_VERSION_1 = (1ULL << 32);
        if (dev_features & VIRTIO_F_VERSION_1) {
            driver_features |= VIRTIO_F_VERSION_1;
        } else {
            // 不支持 modern 特性，直接失败
            mmio_write32(VIRTIO_MMIO_STATUS, VIRTIO_STATUS_FAILED);
            k_puts("virtio-blk: VERSION_1 not offered\r\n");
            return;
        }
        mmio_write_features64(driver_features);

        uint32_t status = mmio_read32(VIRTIO_MMIO_STATUS);
        status |= VIRTIO_STATUS_FEATURES_OK;
        mmio_write32(VIRTIO_MMIO_STATUS, status);

        // 设备会在拒绝时清除 FEATURES_OK
        status = mmio_read32(VIRTIO_MMIO_STATUS);
        if ((status & VIRTIO_STATUS_FEATURES_OK) == 0) {
            mmio_write32(VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FAILED);
            k_puts("virtio-blk: FEATURES_OK rejected\r\n");
            return;
        }
    } else {
        // legacy：不协商任何 feature
        mmio_write32(VIRTIO_MMIO_GUEST_FEATURES_SEL, 0);
        mmio_write32(VIRTIO_MMIO_GUEST_FEATURES, 0);
    }

    if (ver == 1) {
        mmio_write32(VIRTIO_MMIO_GUEST_PAGE_SIZE, PAGE_SIZE);
    }

    mmio_write32(VIRTIO_MMIO_QUEUE_SEL, 0);
    uint32_t qmax = mmio_read32(VIRTIO_MMIO_QUEUE_NUM_MAX);
    if (qmax < QUEUE_SIZE) {
        k_puts("virtio-blk: queue too small\r\n");
        mmio_write32(VIRTIO_MMIO_STATUS, mmio_read32(VIRTIO_MMIO_STATUS) | VIRTIO_STATUS_FAILED);
        return;
    }
    mmio_write32(VIRTIO_MMIO_QUEUE_NUM, QUEUE_SIZE);
    if (ver == 1) {
        mmio_write32(VIRTIO_MMIO_QUEUE_ALIGN, PAGE_SIZE); // Standard 4096
        uintptr_t paddr = (uintptr_t)&g_disk.vq;
        mmio_write32(VIRTIO_MMIO_QUEUE_PFN, (uint32_t)(paddr / PAGE_SIZE));
    } else if (ver == 2) {
        // modern：分别写 desc/avail/used 的物理地址，并置 QueueReady
        uintptr_t desc_pa  = (uintptr_t)&g_disk.vq.desc[0];
        uintptr_t avail_pa = (uintptr_t)&g_disk.vq.avail;
        uintptr_t used_pa  = (uintptr_t)&g_disk.vq.used;

        mmio_write64(VIRTIO_MMIO_QUEUE_DESC_LOW, (uint64_t)desc_pa);
        mmio_write64(VIRTIO_MMIO_QUEUE_DRIVER_LOW, (uint64_t)avail_pa);
        mmio_write64(VIRTIO_MMIO_QUEUE_DEVICE_LOW, (uint64_t)used_pa);

        mmio_write32(VIRTIO_MMIO_QUEUE_READY, 1);
    } else {
        k_puts("virtio-blk: unknown mmio version\r\n");
        mmio_write32(VIRTIO_MMIO_STATUS, mmio_read32(VIRTIO_MMIO_STATUS) | VIRTIO_STATUS_FAILED);
        return;
    }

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
    /*
     * Remote judge machines can have very slow host IO (cold cache / shared FS),
     * so a short timeout will cause false negatives during ext4 mount.
     */
    const uint64_t timeout_ticks = 100000000ULL; // ~10s if timebase is 10MHz

    for (int reset_attempt = 0; reset_attempt < 3; reset_attempt++) {
        int idx[3];
        if (alloc3(idx) < 0) {
            return -1;
        }
        int head = idx[0];

        // 先记录 used.idx，避免设备“秒回”导致我们错过变化
        volatile uint16_t *p_used_idx = &g_disk.vq.used.idx;
        uint16_t last_idx = *p_used_idx;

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

        int kicked = 0;
        uint64_t attempt_start_ticks = r_time();
        uint64_t window_start_ticks = attempt_start_ticks;

        for (uint64_t loops = 0;; loops++) {
            __sync_synchronize();
            if (*p_used_idx != last_idx) {
                int ok = (g_disk.status[head] == 0);
                free_desc(idx[0]);
                free_desc(idx[1]);
                free_desc(idx[2]);
                return ok ? 0 : -1;
            }

            // avoid rdtime overhead on every iteration
            if ((loops & 0x3fffULL) == 0) {
                uint64_t now_ticks = r_time();
                if (now_ticks - window_start_ticks > timeout_ticks) {
                    if (!kicked) {
                        // Try to kick the device once (and clear pending ISR) before reset.
                        uint32_t isr = mmio_read32(VIRTIO_MMIO_INTERRUPT_STATUS);
                        if (isr) {
                            mmio_write32(VIRTIO_MMIO_INTERRUPT_ACK, isr);
                        }
                        mmio_write32(VIRTIO_MMIO_QUEUE_NOTIFY, 0);
                        kicked = 1;
                        window_start_ticks = now_ticks; // give it another full timeout window after kick
                        continue;
                    }
                    break;
                }
            }
        }

        uint64_t end_ticks = r_time();
        uint64_t waited_total = end_ticks - attempt_start_ticks;
        uint64_t waited_window = end_ticks - window_start_ticks;
        k_puts("virtio_blk: timeout\r\n");
        k_puts("  attempt="); k_puthex((uintptr_t)reset_attempt);
        k_puts(" op="); k_puts(write ? "write" : "read");
        k_puts(" sector="); k_puthex((uintptr_t)sector);
        k_puts(" count="); k_puthex((uintptr_t)count);
        k_puts(" waited_ticks="); k_puthex((uintptr_t)waited_total);
        k_puts(" waited_window_ticks="); k_puthex((uintptr_t)waited_window);
        k_puts(" timeout_ticks="); k_puthex((uintptr_t)timeout_ticks);
        k_puts("\r\n");
        k_puts("  used.idx="); k_puthex(*p_used_idx);
        k_puts(" last="); k_puthex(last_idx);
        k_puts(" avail.idx="); k_puthex(g_disk.vq.avail.idx);
        k_puts(" req.status="); k_puthex(g_disk.status[head]);
        k_puts("\r\n");

        virtio_blk_dump_regs();

        free_desc(idx[0]);
        free_desc(idx[1]);
        free_desc(idx[2]);

        // Full device reset + re-init once, then retry.
        if (reset_attempt + 1 < 3) {
            mmio_write32(VIRTIO_MMIO_STATUS, 0);
            __sync_synchronize();
            virtio_blk_init();
        }
    }

    return -1;
}

int virtio_blk_read(uint64_t sector, void *buf, uint32_t count)
{
    return virtio_blk_rw(sector, buf, count, 0);
}

int virtio_blk_write(uint64_t sector, const void *buf, uint32_t count)
{
    return virtio_blk_rw(sector, (void *)buf, count, 1);
}

void virtio_blk_dump_regs(void)
{
    uint32_t magic = mmio_read32(VIRTIO_MMIO_MAGIC_VALUE);
    uint32_t ver = mmio_read32(VIRTIO_MMIO_VERSION);
    uint32_t devid = mmio_read32(VIRTIO_MMIO_DEVICE_ID);
    uint32_t vendor = mmio_read32(VIRTIO_MMIO_VENDOR_ID);
    uint32_t status = mmio_read32(VIRTIO_MMIO_STATUS);
    uint32_t isr = mmio_read32(VIRTIO_MMIO_INTERRUPT_STATUS);

    k_puts("[virtio-blk] mmio dump\r\n");
    k_puts("  MAGIC="); k_puthex(magic);
    k_puts(" VERSION="); k_puthex(ver);
    k_puts(" DEVICE_ID="); k_puthex(devid);
    k_puts(" VENDOR_ID="); k_puthex(vendor);
    k_puts("\r\n");
    k_puts("  STATUS="); k_puthex(status);
    k_puts(" ISR="); k_puthex(isr);
    k_puts("\r\n");

    uint64_t host_features = mmio_read_features64();
    uint64_t driver_features = mmio_read_driver_features64();
    k_puts("  HOST_FEATURES="); k_puthex((uintptr_t)host_features);
    k_puts(" DRIVER_FEATURES="); k_puthex((uintptr_t)driver_features);
    k_puts("\r\n");

    uint32_t saved_qsel = mmio_read32(VIRTIO_MMIO_QUEUE_SEL);
    mmio_write32(VIRTIO_MMIO_QUEUE_SEL, 0);
    uint32_t qmax = mmio_read32(VIRTIO_MMIO_QUEUE_NUM_MAX);
    uint32_t qnum = mmio_read32(VIRTIO_MMIO_QUEUE_NUM);
    k_puts("  QUEUE0: NUM_MAX="); k_puthex(qmax);
    k_puts(" NUM="); k_puthex(qnum);
    if (ver == 1) {
        uint32_t align = mmio_read32(VIRTIO_MMIO_QUEUE_ALIGN);
        uint32_t pfn = mmio_read32(VIRTIO_MMIO_QUEUE_PFN);
        uint32_t pagesz = mmio_read32(VIRTIO_MMIO_GUEST_PAGE_SIZE);
        k_puts(" ALIGN="); k_puthex(align);
        k_puts(" PFN="); k_puthex(pfn);
        k_puts(" PAGE_SIZE="); k_puthex(pagesz);
    } else if (ver == 2) {
        uint32_t ready = mmio_read32(VIRTIO_MMIO_QUEUE_READY);
        uint64_t desc = mmio_read64(VIRTIO_MMIO_QUEUE_DESC_LOW);
        uint64_t driver = mmio_read64(VIRTIO_MMIO_QUEUE_DRIVER_LOW);
        uint64_t device = mmio_read64(VIRTIO_MMIO_QUEUE_DEVICE_LOW);
        k_puts(" READY="); k_puthex(ready);
        k_puts("\r\n");
        k_puts("    DESC="); k_puthex((uintptr_t)desc);
        k_puts(" DRIVER="); k_puthex((uintptr_t)driver);
        k_puts(" DEVICE="); k_puthex((uintptr_t)device);
    }
    k_puts("\r\n");
    mmio_write32(VIRTIO_MMIO_QUEUE_SEL, saved_qsel);
}
