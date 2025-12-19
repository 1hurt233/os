// kernel/mmu.h
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "trap.h"

#define PAGE_SIZE      0x1000UL      // 4 KiB
#define PT_ENTRIES     512           // 每级页表 512 项
#define PAGE_TABLE_PPN_BITS 44       // Sv39 PPN 位数

// PTE 标志位（Sv39）
#define PTE_V  (1ULL << 0) // 仅当 V(Valid) 位为 1 时，页表项才是合法的；
#define PTE_R  (1ULL << 1) // R/W/X 分别控制索引到这个页表项的对应虚拟页面是否允许读/写/取指；
#define PTE_W  (1ULL << 2)
#define PTE_X  (1ULL << 3)
#define PTE_U  (1ULL << 4) // U 控制索引到这个页表项的对应虚拟页面是否在 CPU 处于 U 特权级的情况下是否被允许访问；
#define PTE_G  (1ULL << 5) 
#define PTE_A  (1ULL << 6) // A(Accessed) 记录自从页表项上的这一位被清零之后，页表项的对应虚拟页面是否被访问过；
#define PTE_D  (1ULL << 7) // D(Dirty) 则记录自从页表项上的这一位被清零之后，页表项的对应虚拟页表是否被修改过。
// 软件自用位（Sv39 的 RSW[1:0]），硬件忽略
#define PTE_SW_SHARE (1ULL << 8)

typedef uint64_t pte_t;

// 简单页表结构：只保存根页表 PPN
typedef struct {
    uint64_t root_ppn;   // 物理页号
} PageTable;

// 建立内核页表的恒等映射
void kernel_pagetable_init(PageTable *pt);

// 启用 Sv39 分页（写 satp + sfence）
void mmu_enable(PageTable *pt);

// 低层接口：在 pt 中插入 VA->PA 的映射 (flags 包含 R/W/X/V/U 等)
void pt_map(PageTable *pt, uintptr_t va, uintptr_t pa, uint64_t flags);
void pt_unmap(PageTable *pt, uintptr_t va);

// 计算 satp = MODE(8,Sv39) | PPN
uint64_t make_satp(PageTable *pt);

// 为 app_id 构建用户地址空间页表；把一些关键信息返回出来
void user_pagetable_build(int app_id, PageTable *pt, TrapContext **trap_cx, uint64_t *satp);

void user_pagetable_clone(PageTable *new_pt, TrapContext **new_trap_cx, uint64_t *new_satp,
                          PageTable *old_pt, TrapContext *old_trap_cx);

void user_pagetable_destroy(PageTable *pt);

uintptr_t user_va_to_kva(PageTable *pt, uintptr_t va);

// Copy helpers used by syscalls/filesystem
int copy_to_user(PageTable *pt, uintptr_t u_dst, const void *k_src, size_t len);
int copy_from_user(PageTable *pt, void *k_dst, uintptr_t u_src, size_t len);

// 暴露物理内存分配接口
uintptr_t alloc_frame(void);
void free_frame(uintptr_t pa);

// 获取内核全局页表
PageTable *get_kernel_pagetable(void);

/* ---- 地址空间布局常量 ---- */
#define USER_CODE_START    0x00400000UL         // app 代码 VA
#define USER_STACK_TOP     0x00800000UL
#define USER_STACK_SIZE    (0x10000UL)          // 64KB
