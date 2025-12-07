// kernel/mmu.c
#include "mmu.h"
#include "csr.h"
#include "sbi.h"
#include "app.h" 

// 来自链接脚本，标记内核镜像末尾地址
extern char _ekernel[];

/* ------------  简单物理页帧分配器：从 _ekernel 往后 bump  ------------ */

static uintptr_t frame_alloc_curr = 0;
static uintptr_t frame_alloc_end  = 0;  // 简单起见，配成 128M 的末尾

static void frame_allocator_init(void)
{
    if (frame_alloc_curr != 0) return;

    // 内核镜像结束（物理/虚拟 == 同时）
    uintptr_t start = (uintptr_t)_ekernel;

    // 向上按页对齐
    start = (start + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    // 你的内存是 0x80200000 + 128M，简单设一个上界
    frame_alloc_curr = start;
    frame_alloc_end  = 0x80200000UL + (128UL << 20);  //物理页帧分配器可用的物理内存范围是 [0x80200000, 0x88200000)
}

static uintptr_t alloc_frame(void) // 分配一页内存
{
    frame_allocator_init();
    if (frame_alloc_curr >= frame_alloc_end) {
        return 0;  // out of memory
    }
    uintptr_t pa = frame_alloc_curr;
    frame_alloc_curr += PAGE_SIZE;
    return pa;
}

// 简单清零
static void k_memset(void *dst, int c, unsigned long n)
{
    unsigned char *p = (unsigned char *)dst;
    while (n--) *p++ = (unsigned char)c;
}

/* ------------  PTE 辅助宏 ------------ */

/*
pte表项： [63 .......... 10][9..8][7........0]
    [PPN：指向下一层页表或物理页框的物理页号][保留][flag bits]

*/

static inline uint64_t pte_flags(pte_t pte) {
    return pte & 0xFFULL;
} //取出低 8 位的 flag（V R W X U G A D）判断页是否可读/可写/可执行

static inline uint64_t pte_ppn(pte_t pte) {
    return (pte >> 10) & ((1ULL << PAGE_TABLE_PPN_BITS) - 1);
} //取出页表项里的物理页号（PPN）得到下一级页表或物理页框的物理编号

static inline uintptr_t pte_pa(pte_t pte) {
    return pte_ppn(pte) << 12;
} //把 PPN 变回物理地址（左移 12 位）pte_pa(pte) → 指向实际物理页的首地址

static inline pte_t pte_make(uint64_t ppn, uint64_t flags) {
    return (ppn << 10) | (flags & 0xFFULL);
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

/* ------------  内核页表构建 & 启用分页 ------------ */
//给内核创建一个 Sv39 根页表，并把一段物理内存做“VA = PA”的恒等映射
extern char strampoline[];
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

    // 这里我们先简单粗暴地把 [0x80200000, 0x81000000) 做恒等映射
    // 够覆盖内核 + app + 用户栈
    uintptr_t start = 0x80200000UL;
    uintptr_t end   = 0x81000000UL;

    for (uintptr_t pa = start; pa < end; pa += PAGE_SIZE) {
        uint64_t flags = PTE_R | PTE_W | PTE_X ;

        // 从 APP_BASE_ADDRESS 往上的区域给用户用，打上 U 位
        if (pa >= APP_BASE_ADDRESS) {
            flags |= PTE_U;
        }

        pt_map(pt, pa, pa, flags);
    }

        // 2. 专门映射 trampoline：VA=TRAMPOLINE, PA=strampoline 所在页
    uintptr_t tramp_pa = (uintptr_t)strampoline & ~(PAGE_SIZE - 1);
    uintptr_t tramp_va = TRAMPOLINE;

    pt_map(pt, tramp_va, tramp_pa,
                  PTE_R | PTE_X | PTE_V);  // U bit 清零（用户不能直接执行）

    k_puts("[mmu] kernel pagetable init done\n");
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

#define USER_CODE_START    0x00400000UL         // app 代码 VA
#define USER_STACK_TOP     0x00800000UL
#define USER_STACK_SIZE    (0x10000UL)          // 64KB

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


// 把用户态虚拟地址 va，从用户页表 pt 映射到“内核能访问的虚拟地址”
// 这里因为内核页表对物理内存做了恒等映射（va == pa），
// 所以：kernel_va = pa = (ppn << 12) | (va & 0xfff)
uintptr_t user_va_to_kva(PageTable *pt, uintptr_t va)
{
    pte_t *pte = walk_create(pt, va);
    if (!pte || !(*pte & PTE_V)) {
        return 0;
    }
    uintptr_t pa = (pte_ppn(*pte) << 12) | (va & 0xFFF);
    // 内核页表是恒等映射，所以可以直接把 pa 当作 kernel VA 用
    return pa;
}