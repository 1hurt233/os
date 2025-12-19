// kernel/mmu.c
#include "mmu.h"
#include "csr.h"
#include "sbi.h"
#include "app.h" 
#include "kerrno.h"

// 来自链接脚本，标记内核镜像末尾地址
extern char _ekernel[];

/* ------------  简单物理页帧分配器：从 _ekernel 往后 bump  ------------ */

static uintptr_t frame_alloc_curr = 0;
static uintptr_t frame_alloc_end  = 0;  // 简单起见，配成 128M 的末尾

// 记录分配器真正负责的物理内存起点（会跳过 app 区）
static uintptr_t frame_alloc_base = 0;

// 一个简单的“回收栈式 free list”
#define MAX_FREE_FRAMES 32768   // 128MiB / 4KiB = 32768

static uintptr_t frame_free_list[MAX_FREE_FRAMES];
static size_t    frame_free_cnt = 0;
static uint16_t  frame_refcnt[MAX_FREE_FRAMES];

static void frame_allocator_init(void);

static inline int frame_index(uintptr_t pa)
{
    if (pa < frame_alloc_base || pa >= frame_alloc_end) return -1;
    return (int)((pa - frame_alloc_base) / PAGE_SIZE);
}

static void frame_inc_ref(uintptr_t pa)
{
    frame_allocator_init();
    pa &= ~(PAGE_SIZE - 1);
    int idx = frame_index(pa);
    if (idx < 0) return;
    if (frame_refcnt[idx] != 0xffff) {
        frame_refcnt[idx]++;
    }
}

static void frame_allocator_init(void)
{
    if (frame_alloc_curr != 0) return;

    // 1. 先从内核镜像末尾开始
    uintptr_t start = (uintptr_t)_ekernel;
    start = (start + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    // 2. 再跳过所有 app 二进制占用的物理区间
    //    [APP_BASE_ADDRESS, APP_BASE_ADDRESS + MAX_APP_NUM * APP_SIZE_LIMIT)
    uintptr_t app_end = APP_BASE_ADDRESS + (uintptr_t)APP_SIZE_LIMIT * MAX_APP_NUM;
    if (start < app_end) {
        start = app_end;
    }

    frame_alloc_base = start;
    frame_alloc_curr = start;
    frame_alloc_end  = 0x80200000UL + (128UL << 20);  // [0x80200000, 0x88200000)
}


// 简单清零
static void k_memset(void *dst, int c, unsigned long n)
{
    unsigned char *p = (unsigned char *)dst;
    while (n--) *p++ = (unsigned char)c;
}

uintptr_t alloc_frame(void) // 分配一页内存
{
    frame_allocator_init();

    // 1. 优先用回收的页帧
    if (frame_free_cnt > 0) {
        uintptr_t pa = frame_free_list[--frame_free_cnt];
        // 为了安全，这里也顺手清零
        k_memset((void *)pa, 0, PAGE_SIZE);
        int idx = frame_index(pa);
        if (idx >= 0) frame_refcnt[idx] = 1;
        return pa;
    }

    // 2. 否则从连续区间 bump 一页
    if (frame_alloc_curr >= frame_alloc_end) {
        k_puts("[alloc_frame] pa=");
        k_puthex(frame_alloc_curr);
        k_putc('\n');
        return 0;  // out of memory
    }
    uintptr_t pa = frame_alloc_curr;
    frame_alloc_curr += PAGE_SIZE;

    // 关键：清零分配的物理页，防止脏数据导致诡异 bug
    k_memset((void *)pa, 0, PAGE_SIZE);

    int idx = frame_index(pa);
    if (idx >= 0) frame_refcnt[idx] = 1;

    return pa;
}

void free_frame(uintptr_t pa)
{
    if (pa == 0) return;

    frame_allocator_init(); // 确保 base/end 初始化好

    // 只回收分配器负责的区间
    if (pa < frame_alloc_base || pa >= frame_alloc_end) {
        return;
    }

    // 对齐到页
    pa &= ~(PAGE_SIZE - 1);

    int idx = frame_index(pa);
    if (idx >= 0) {
        if (frame_refcnt[idx] > 1) {
            frame_refcnt[idx]--;
            return;
        }
        if (frame_refcnt[idx] == 1) {
            frame_refcnt[idx] = 0;
        } else {
            return; // double free or unmanaged
        }
    }

    if (frame_free_cnt < MAX_FREE_FRAMES) {
        frame_free_list[frame_free_cnt++] = pa;
    } else {
        // free list 满了就不管了（内存泄漏，总比乱 free 强）
        // 你也可以在这里 k_puts("[mmu] frame_free_list full\n");
    }
}

static void k_memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) {
        *d++ = *s++;
    }
}

/* ------------  PTE 辅助宏 ------------ */

/*
pte表项： [63 .......... 10][9..8][7........0]
    [PPN：指向下一层页表或物理页框的物理页号][保留][flag bits]

*/

static inline uint64_t pte_flags(pte_t pte) {
    return pte & 0x3FFULL;
} //取出低 8 位的 flag（V R W X U G A D）判断页是否可读/可写/可执行

static inline uint64_t pte_ppn(pte_t pte) {
    return (pte >> 10) & ((1ULL << PAGE_TABLE_PPN_BITS) - 1);
} //取出页表项里的物理页号（PPN）得到下一级页表或物理页框的物理编号

static inline uintptr_t pte_pa(pte_t pte) {
    return pte_ppn(pte) << 12;
} //把 PPN 变回物理地址（左移 12 位）pte_pa(pte) → 指向实际物理页的首地址

static inline pte_t pte_make(uint64_t ppn, uint64_t flags) {
    return (ppn << 10) | (flags & 0x3FFULL);
} //组合 PPN 和 flag 生成一个新的 PTE建立新映射时用：pte_make(pa>>12, PTE_R | PTE_W | PTE_X | PTE_V)

static inline int pte_valid(pte_t pte) {
    return (pte & PTE_V) != 0;
} //检查 V 位是否为 1 判断该 PTE 是否有效（页是否存在）

/* ------------  多级页表：walk & map ------------ */


/*
Sv39 页表的结构:

Sv39 虚拟地址是 39 位（最高一位符号扩展），按 3 级页表划分：

VPN[2] = VA[38:30] （高 9 位）

VPN[1] = VA[29:21]

VPN[0] = VA[20:12]

page offset = VA[11:0]

每一级页表有 512 (= 2^9) 个条目，每个条目都是一个 64-bit PTE：

如果 V=1 且 R/W/X 之一为 1 → 叶子 PTE：映射一个页或大页

如果 V=1 且 R=W=X=0 → 中间 PTE：指向一个下一层页表



*/
// 只查询，不创建中间页表的 walk
static pte_t *walk(PageTable *pt, uintptr_t va)
{
    uint64_t vpn[3];
    vpn[0] = (va >> 12) & 0x1FF;
    vpn[1] = (va >> 21) & 0x1FF;
    vpn[2] = (va >> 30) & 0x1FF;

    uintptr_t ppn = pt->root_ppn;
    pte_t *table = (pte_t *)(ppn << 12);

    for (int level = 2; level > 0; level--) {
        pte_t *entry = &table[vpn[level]];
        if (!pte_valid(*entry)) {
            return NULL;
        }
        ppn   = pte_ppn(*entry);
        table = (pte_t *)(ppn << 12);
    }
    return &table[vpn[0]];
}

static pte_t *walk_create(PageTable *pt, uintptr_t va)
{
// 在一个 Sv39 页表里，根据虚拟地址 VA 找到/创建它对应的“最低一层 PTE”，并返回这个 PTE 的指针
    uint64_t vpn[3];
    vpn[0] = (va >> 12) & 0x1FF;
    vpn[1] = (va >> 21) & 0x1FF;
    vpn[2] = (va >> 30) & 0x1FF;

    // root 页表物理地址
    uintptr_t ppn = pt->root_ppn;
    pte_t *table = (pte_t *)(ppn << 12); // table[vpn[]]

    for (int level = 2; level > 0; level--) {
        pte_t *entry = &table[vpn[level]];
        if (!pte_valid(*entry)) {
            // 分配一个新的中间页表
            uintptr_t new_pa = alloc_frame();
            if (new_pa == 0) {
                k_puts("[mmu] alloc_frame failed in walk_create\n");
                while (1) {}
            }
            k_memset((void *)new_pa, 0, PAGE_SIZE);
            uint64_t new_ppn = new_pa >> 12;
            *entry = pte_make(new_ppn, PTE_V);  // 仅 V=1，表示下一层页表
        }
        // 下一级页表
        ppn   = pte_ppn(*entry);
        table = (pte_t *)(ppn << 12); //取到 *entry 指向的 pte 指向的物理地址
    }
    // 最底层 PTE
    return &table[vpn[0]];
}

void pt_map(PageTable *pt, uintptr_t va, uintptr_t pa, uint64_t flags)
{
    pte_t *entry = walk_create(pt, va);
    uint64_t ppn = pa >> 12;
    *entry = pte_make(ppn, flags | PTE_V);
}

void pt_unmap(PageTable *pt, uintptr_t va)
{
    pte_t *entry = walk(pt, va);
    if (!entry || !pte_valid(*entry)) {
        return;
    }
    uint64_t flags = pte_flags(*entry);
    uintptr_t pa = pte_pa(*entry);
    if ((flags & (PTE_R | PTE_W | PTE_X)) && (flags & PTE_U)) {
        if (pa >= frame_alloc_base && pa < frame_alloc_end) {
            free_frame(pa);
        }
    }
    *entry = 0;
}

/* ------------  内核页表构建 & 启用分页 ------------ */
//给内核创建一个 Sv39 根页表，并把一段物理内存做“VA = PA”的恒等映射
extern char strampoline[];
// 暴露内核页表
static PageTable k_pt;
static int k_pt_inited = 0;

void kernel_pagetable_init(PageTable *pt)
{
    // 分配一个根页表
    uintptr_t root_pa = alloc_frame();
    if (root_pa == 0) {
        k_puts("[mmu] alloc root page table failed\n");
        while (1) {}
    }
    k_memset((void *)root_pa, 0, PAGE_SIZE);
    pt->root_ppn = root_pa >> 12;

    // 这里把内核可用的物理内存区间做恒等映射（VA = PA）。
    // 必须覆盖 alloc_frame() 可能返回的所有页帧，否则内核对 (void*)pa 的读写会触发缺页。
    // frame_allocator_init() 里我们把 frame_alloc_end 设置为 0x80200000 + 128MiB。
    uintptr_t start = 0x80200000UL;
    uintptr_t end   = 0x80200000UL + (128UL << 20);  // [0x80200000, 0x88200000)

    for (uintptr_t pa = start; pa < end; pa += PAGE_SIZE) {
        uint64_t flags = PTE_R | PTE_W | PTE_X ;

        // 从 APP_BASE_ADDRESS 往上的区域给用户用，打上 U 位
        if (pa >= APP_BASE_ADDRESS) {
            flags |= PTE_U;
        }

        pt_map(pt, pa, pa, flags);
    }

    // Map VirtIO MMIO (needed after enabling paging).
    // virtio-blk driver accesses VIRTIO0_BASE = 0x10001000.
    // If we don't map this region in kernel page table, any disk I/O after
    // Sv39 enabled will trigger a page fault in S-mode.
    {
        const uintptr_t VIRTIO0_BASE = 0x10001000UL;
        const uintptr_t mmio_pa = VIRTIO0_BASE & ~(PAGE_SIZE - 1);
        const uintptr_t mmio_va = mmio_pa;
        pt_map(pt, mmio_va, mmio_pa, PTE_R | PTE_W);
    }

        // 2. 专门映射 trampoline：VA=TRAMPOLINE, PA=strampoline 所在页
    uintptr_t tramp_pa = (uintptr_t)strampoline & ~(PAGE_SIZE - 1);
    uintptr_t tramp_va = TRAMPOLINE;

    pt_map(pt, tramp_va, tramp_pa,
                  PTE_R | PTE_X | PTE_V);  // U bit 清零（用户不能直接执行）

    k_puts("[mmu] kernel pagetable init done\n");
    
    // 保存一份全局副本，或者调用者传进来的 pt 就是全局的？
    // main.c 里定义了 PageTable kpt; kernel_pagetable_init(&kpt);
    // 我们这里直接用全局变量
    k_pt = *pt;
    k_pt_inited = 1;
}

PageTable *get_kernel_pagetable(void) {
    if (!k_pt_inited) return NULL; // Should panic
    return &k_pt;
}

void mmu_enable(PageTable *pt)
{
    uint64_t ppn = pt->root_ppn & ((1ULL << PAGE_TABLE_PPN_BITS) - 1);
    uint64_t satp_val = (8ULL << 60) | ppn;  // MODE=8(Sv39), ASID=0

    w_satp(satp_val);
    sfence_vma();

    k_puts("[mmu] Sv39 enabled\n");
}

// 假设 Sv39 PPN 只有 44 bits
uint64_t make_satp(PageTable *pt) {
    uint64_t ppn = pt->root_ppn & ((1ULL << 44) - 1);
    // MODE=8(Sv39), ASID=0, PPN=ppn
    return (8ULL << 60) | ppn;
}

/* ---- app 镜像信息，按你自己的方式实现 ---- */

// 这些函数需要你按自己内存布局实现
extern uint8_t _app_bin_start[];  // 所有 app 镜像打包在一起的起始
extern uint8_t _app_bin_end[];
extern uint64_t _num_app;
extern uint64_t _app_start[];     // 每个 app 在镜像里的偏移等（只示意）

static uintptr_t app_image_start_pa(int app_id) {
    // 这里仅示意：假设 _app_start[app_id] 是偏移
    return (uintptr_t)_app_bin_start + _app_start[app_id];
}

static size_t app_image_size(int app_id) {
    // 假设 _app_start[i+1] - _app_start[i] 是长度
    if (app_id + 1 < (int)_num_app) {
        return _app_start[app_id + 1] - _app_start[app_id];
    } else {
        return (uintptr_t)_app_bin_end - (uintptr_t)_app_bin_start - _app_start[app_id];
    }
}

/* ---- 地址空间布局常量 ---- */

void user_pagetable_build(int app_id, PageTable *pt,
                          TrapContext **trap_cx, uint64_t *satp) {
    extern char strampoline[];

    uintptr_t root_pa = alloc_frame();
    k_memset((void *)root_pa, 0, PAGE_SIZE);
    pt->root_ppn = root_pa >> 12;

    // 映射 trampoline
    uintptr_t tramp_pa = (uintptr_t)strampoline & ~(PAGE_SIZE - 1);
    pt_map(pt, TRAMPOLINE, tramp_pa, PTE_R | PTE_X | PTE_V);

    // 映射用户代码区（不同 app 分区）
    uintptr_t app_pa = APP_BASE_ADDRESS + app_id * APP_SIZE_LIMIT;
    for (uintptr_t off = 0; off < APP_SIZE_LIMIT; off += PAGE_SIZE)
        pt_map(pt, 0x00400000 + off, app_pa + off, PTE_R | PTE_W | PTE_X | PTE_U | PTE_V);

    // 映射用户栈
    for (uintptr_t va = 0x00800000 - 0x10000; va < 0x00800000; va += PAGE_SIZE)
        pt_map(pt, va, alloc_frame(), PTE_R | PTE_W | PTE_U | PTE_V);

    // TrapContext 一页
    uintptr_t trap_pa = alloc_frame();
    pt_map(pt, TRAP_CONTEXT, trap_pa, PTE_R | PTE_W | PTE_U | PTE_V);
    *trap_cx = (TrapContext *)trap_pa;

    *satp = make_satp(pt);
}

static void clone_user_pages_rec(PageTable *new_pt, uintptr_t table_pa, int level, uintptr_t va_base)
{
    pte_t *table = (pte_t *)table_pa;
    for (int i = 0; i < PT_ENTRIES; i++) {
        pte_t pte = table[i];
        if (!pte_valid(pte)) continue;

        uintptr_t va = va_base | ((uintptr_t)i << (12 + level * 9));
        uint64_t flags = pte_flags(pte);

        if (flags & (PTE_R | PTE_W | PTE_X)) {
            if (!(flags & PTE_U)) continue;
            if (va == TRAP_CONTEXT) continue;

            uintptr_t old_pa = pte_pa(pte);
            if (flags & PTE_SW_SHARE) {
                frame_inc_ref(old_pa);
                pt_map(new_pt, va, old_pa, flags);
            } else {
                uintptr_t new_pa = alloc_frame();
                if (!new_pa) {
                    k_puts("[mmu] alloc_frame failed in user_pagetable_clone\n");
                    while (1) {}
                }
                k_memcpy((void *)new_pa, (void *)old_pa, PAGE_SIZE);
                pt_map(new_pt, va, new_pa, flags);
            }
        } else {
            if (level == 0) continue;
            clone_user_pages_rec(new_pt, pte_pa(pte), level - 1, va);
        }
    }
}

void user_pagetable_clone(PageTable *new_pt, TrapContext **new_trap_cx, uint64_t *new_satp,
                          PageTable *old_pt, TrapContext *old_trap_cx)
{
    extern char strampoline[];

    uintptr_t root_pa = alloc_frame();
    k_memset((void *)root_pa, 0, PAGE_SIZE);
    new_pt->root_ppn = root_pa >> 12;

    // 映射 trampoline
    uintptr_t tramp_pa = (uintptr_t)strampoline & ~(PAGE_SIZE - 1);
    pt_map(new_pt, TRAMPOLINE, tramp_pa, PTE_R | PTE_X | PTE_V);

    // 复制用户态可访问的页（包含动态链接器等高地址映射）：
    // 递归遍历旧页表，只复制带 U 位的叶子页；跳过 TRAP_CONTEXT（会单独分配）。
    if (old_pt && old_pt->root_ppn) {
        clone_user_pages_rec(new_pt, old_pt->root_ppn << 12, 2, 0);
    }

    // TrapContext 一页
    uintptr_t trap_pa = alloc_frame();
    pt_map(new_pt, TRAP_CONTEXT, trap_pa, PTE_R | PTE_W | PTE_U | PTE_V);
    *new_trap_cx = (TrapContext *)trap_pa;
    
    *new_satp = make_satp(new_pt);
}


// 递归释放用户页表：释放所有 U=1 的叶子页 + 所有中间页表
static void free_user_pagetable_rec(uintptr_t table_pa, int level)
{
    pte_t *table = (pte_t *)table_pa;

    for (int i = 0; i < PT_ENTRIES; i++) {
        pte_t pte = table[i];
        if (!pte_valid(pte)) {
            continue;
        }

        uint64_t flags = pte_flags(pte);
        uintptr_t pa   = pte_pa(pte);

        if (flags & (PTE_R | PTE_W | PTE_X)) {
            // 叶子映射：只回收用户态的页（带 U 位），避免误 free trampoline 等内核页
            if ((flags & PTE_U) &&
                pa >= frame_alloc_base && pa < frame_alloc_end) {
                free_frame(pa);
            }
            table[i] = 0;
        } else {
            // 中间页表：递归进入下一层
            if (level > 0) {
                free_user_pagetable_rec(pa, level - 1);
            }
            // 释放这个中间页表自身
            if (pa >= frame_alloc_base && pa < frame_alloc_end) {
                free_frame(pa);
            }
            table[i] = 0;
        }
    }
}

void user_pagetable_destroy(PageTable *pt)
{
    if (!pt || pt->root_ppn == 0) return;

    uintptr_t root_pa = pt->root_ppn << 12;

    // 递归释放所有子页表和叶子
    free_user_pagetable_rec(root_pa, 2);

    // 最后释放 root 自己
    if (root_pa >= frame_alloc_base && root_pa < frame_alloc_end) {
        free_frame(root_pa);
    }

    pt->root_ppn = 0;
}

// 把用户态虚拟地址 va，从用户页表 pt 映射到“内核能访问的虚拟地址”
// 这里因为内核页表对物理内存做了恒等映射（va == pa），
// 所以：kernel_va = pa = (ppn << 12) | (va & 0xfff)
uintptr_t user_va_to_kva(PageTable *pt, uintptr_t va)
{
    pte_t *pte = walk(pt, va);   // ⭐ 不再创建新的页表/页
    if (!pte || !(*pte & PTE_V)) {
        return 0;
    }
    uint64_t flags = pte_flags(*pte);
    if (!(flags & PTE_U)) {
        return 0;
    }
    uintptr_t pa = (pte_ppn(*pte) << 12) | (va & 0xFFF);
    // 内核页表是恒等映射，所以可以直接把 pa 当作 kernel VA 用
    return pa;
}

// 将内核数据拷贝到用户空间
int copy_to_user(PageTable *pt, uintptr_t u_dst, const void *k_src, size_t len)
{
    uint8_t *src = (uint8_t *)k_src;
    size_t copied = 0;

    while (copied < len) {
        uintptr_t va = u_dst + copied;
        pte_t *pte = walk(pt, va);
        if (!pte || !(*pte & PTE_V)) return -EFAULT;
        uint64_t flags = pte_flags(*pte);
        if (!(flags & PTE_U) || !(flags & PTE_W)) return -EFAULT;
        uintptr_t kva = (pte_ppn(*pte) << 12) | (va & 0xFFF);

        // 计算当前页剩余可写长度
        size_t page_offset = va & (PAGE_SIZE - 1);
        size_t page_remain = PAGE_SIZE - page_offset;
        size_t chunk = len - copied;
        if (chunk > page_remain) chunk = page_remain;

        k_memcpy((void *)kva, src + copied, chunk);
        copied += chunk;
    }
    return 0;
}

// 从用户空间拷贝数据到内核
int copy_from_user(PageTable *pt, void *k_dst, uintptr_t u_src, size_t len)
{
    uint8_t *dst = (uint8_t *)k_dst;
    size_t copied = 0;

    while (copied < len) {
        uintptr_t va = u_src + copied;
        pte_t *pte = walk(pt, va);
        if (!pte || !(*pte & PTE_V)) return -EFAULT;
        uint64_t flags = pte_flags(*pte);
        if (!(flags & PTE_U) || !(flags & PTE_R)) return -EFAULT;
        uintptr_t kva = (pte_ppn(*pte) << 12) | (va & 0xFFF);

        size_t page_offset = va & (PAGE_SIZE - 1);
        size_t page_remain = PAGE_SIZE - page_offset;
        size_t chunk = len - copied;
        if (chunk > page_remain) chunk = page_remain;

        k_memcpy(dst + copied, (void *)kva, chunk);
        copied += chunk;
    }
    return 0;
}
