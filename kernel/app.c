#include <stdint.h>
#include "app.h"
#include "sbi.h"
#include "trap.h"
#include "csr.h"
#include "mmu.h"  // for load_elf_for_task dependencies
#include "task.h" // for Task definition if needed, though we usually pass Task*

extern uintptr_t _num_app[];
extern char _app_names[];
// #define USER_STACK_TOP  0x80800000UL // 定义在 mmu.h
static TrapContext user_cx;
extern void __restore(void *);   // from trap.S

/* _num_app 在 kernel/link_app.S 里定义：
   布局为：
   [0] = app 数量
   [1] = app_0_start
   [2] = app_1_start
   ...
   [n] = app_{n-1}_start
   [n+1] = app_{n-1}_end
*/

struct AppManager {
    size_t    num_app;
    size_t    current_app;
    uintptr_t app_start[MAX_APP_NUM + 1];   // 多一个 end
    const char *app_names[MAX_APP_NUM];
};

static struct AppManager app_manager;
static int app_manager_inited = 0;

void app_init(void)
{
    if (app_manager_inited) return;

    const uintptr_t *p = _num_app;   
    size_t num_app = (size_t)p[0];
    if (num_app > MAX_APP_NUM) {
        num_app = MAX_APP_NUM;
    }

    app_manager.num_app     = num_app;
    app_manager.current_app = 0;

    const uintptr_t *app_start_raw = p + 1;
    for (size_t i = 0; i <= num_app; i++) {
        app_manager.app_start[i] = app_start_raw[i];
    }

    // 解析 app names
    const char *name_ptr = _app_names;
    for (size_t i = 0; i < num_app; i++) {
        app_manager.app_names[i] = name_ptr;
        // Skip current string
        while (*name_ptr != '\0') name_ptr++;
        name_ptr++; // skip \0
    }

    k_puts("[app_init] num_app = ");
    k_puthex(num_app);
    k_putc('\n');

    for (size_t i = 0; i < num_app; i++) {
        k_puts("[app_init] app ");
        k_putc('0' + i);
        k_puts(" start=");
        k_puthex(app_manager.app_start[i]);
        k_puts(" end=");
        k_puthex(app_manager.app_start[i+1]);
        k_putc('\n');
    }
    app_manager_inited = 1;
}

// 根据名字查找 app_id
int app_find_by_name(const char *name) {
    if (!app_manager_inited) app_init();
    
    for (size_t i = 0; i < app_manager.num_app; i++) {
        const char *n = app_manager.app_names[i];
        const char *p = name;
        // 简单的字符串比较
        while (*n && *p && *n == *p) {
            n++; p++;
        }
        if (*n == '\0' && *p == '\0') {
            return (int)i;
        }
    }
    return -1;
}

/* 自己实现 memset/memcpy，避免依赖 libc */
static void *k_memset(void *dst, int c, size_t n) {
    unsigned char *p = dst;
    while (n--) {
        *p++ = (unsigned char)c;
    }
    return dst;
}

static void *k_memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

size_t app_num(void) {
    if (!app_manager_inited) {
        app_init();
    }
    return app_manager.num_app;
}

// 新增 getters
size_t app_get_size(int app_id) {
    if (!app_manager_inited) app_init();
    if (app_id < 0 || app_id >= app_manager.num_app) return 0;
    return app_manager.app_start[app_id + 1] - app_manager.app_start[app_id];
}

const uint8_t *app_get_data(int app_id) {
    if (!app_manager_inited) app_init();
    if (app_id < 0 || app_id >= app_manager.num_app) return NULL;
    return (const uint8_t *)app_manager.app_start[app_id];
}

const char *app_get_name(int app_id) {
    if (!app_manager_inited) app_init();
    if (app_id < 0 || app_id >= app_manager.num_app) return NULL;
    return app_manager.app_names[app_id];
}

void app_load_all()
{
    k_puts("app loading...\n");
    app_init();

    for (size_t i = 0; i < app_manager.num_app; i++) {
        uintptr_t start = app_manager.app_start[i];
        uintptr_t end   = app_manager.app_start[i + 1];
        size_t len      = (size_t)(end - start);

        uintptr_t base = app_base(i);

        // 1) 清空该 app 对应的整个预留空间
        k_memset((void *)base, 0, APP_SIZE_LIMIT);

        // 2) 把 .data 里打包的 app 二进制搬过去
        k_memcpy((void *)base, (const void *)start, len);
    }

    // 刷新指令缓存，防止 CPU 执行到旧指令
    __asm__ volatile("fence.i" ::: "memory");
    k_puts("loading done\n");
}

/* =============================================================
   ELF Loader: 
   从内存缓冲区解析 ELF，并装载到任务的地址空间。
   
   注意：这需要 mmu.h 里的 user_pagetable_build / user_pagetable_destroy 等支持，
   或者我们需要在这里手动操作页表。
   目前 user_pagetable_build 是硬编码了“按 app_id 映射物理内存”的逻辑 (kernel/mmu.c)。
   我们需要一个新的逻辑：
     1. 创建空的用户页表
     2. 解析 ELF segments
     3. 为每个 segment 分配物理页，拷贝数据，建立映射
   
   为了保持简单，我们暂时复用 mmu.c 里的 user_pagetable_build，
   但那个函数是专门给“预加载好的物理内存”用的。
   
   所以这里我们需要一个新的 helper: user_pagetable_load_elf()
   或者修改 mmu.c。
   
   鉴于 mmu.c 里 user_pagetable_build 逻辑比较死板，我们在这里实现一个 load_elf_for_task，
   它会负责重建页表。
   ============================================================= */

// 为了不修改太多 mmu.c，我们先在 mmu.c 里加一个通用的 user_pagetable_new() 
// 然后在这里手动 map。
// 但现在 mmu.c 没暴露太多接口。
// 
// 我们先复用现有的 app_load_all 逻辑，它把 ELF 搬到了物理内存的固定位置 (APP_BASE_ADDRESS + id*SIZE)。
// 如果我们想支持任意 ELF，就需要动态分配物理页。
// 
// 我们的目标是：sys_exec(path) -> read file -> load elf
// 
// 实现步骤：
// 1. 回收旧页表 (user_pagetable_destroy)
// 2. 分配新页表 (alloc_frame -> root_ppn)
// 3. 映射 trampoline / trap_cx
// 4. 解析 ELF，遍历 Program Headers
// 5. 对每个 LOAD segment：分配物理页，copy 数据，map 到 va
// 6. 映射用户栈
// 7. 更新 task->user_satp, task->trap_cx->sepc 等

// ELF 定义
typedef struct {
    uint8_t e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr;

#define PT_LOAD 1
#define PF_X 0x1
#define PF_W 0x2
#define PF_R 0x4

// 辅助：从 mmu.c 借用一些函数（如果没暴露需要在 mmu.h 声明）
// 这里假设 mmu.h 暴露了:
//   alloc_frame() 
//   pt_map()
//   make_satp()
//   TRAMPOLINE / TRAP_CONTEXT 常量
//   strampoline 符号
extern uintptr_t alloc_frame(void);
extern void pt_map(PageTable *pt, uintptr_t va, uintptr_t pa, uint64_t flags);
extern uint64_t make_satp(PageTable *pt);
extern char strampoline[];

int load_elf_for_task(Task *t, const uint8_t *elf_data, size_t elf_size, TrapContext *cx)
{
    // 1. 简单的 ELF 检查
    Elf64_Ehdr *ehdr = (Elf64_Ehdr *)elf_data;
    if (elf_size < sizeof(Elf64_Ehdr)) return -1;
    if (ehdr->e_ident[0] != 0x7f || ehdr->e_ident[1] != 'E' ||
        ehdr->e_ident[2] != 'L' || ehdr->e_ident[3] != 'F') {
        return -1;
    }

    // 2. 销毁旧页表
    if (t->user_satp) {
        user_pagetable_destroy(&t->user_pt);
        t->user_satp = 0;
    }

    // 3. 创建新页表根
    uintptr_t root_pa = alloc_frame();
    if (!root_pa) return -1;
    k_memset((void *)root_pa, 0, PAGE_SIZE);
    t->user_pt.root_ppn = root_pa >> 12;

    // 4. 映射 trampoline
    uintptr_t tramp_pa = (uintptr_t)strampoline & ~(PAGE_SIZE - 1);
    pt_map(&t->user_pt, TRAMPOLINE, tramp_pa, PTE_R | PTE_X | PTE_V);

    // 5. 遍历 Program Headers 并加载
    Elf64_Phdr *phdrs = (Elf64_Phdr *)(elf_data + ehdr->e_phoff);
    for (int i = 0; i < ehdr->e_phnum; i++) {
        Elf64_Phdr *ph = &phdrs[i];
        if (ph->p_type != PT_LOAD) continue;

        uint64_t vaddr = ph->p_vaddr;
        uint64_t memsz = ph->p_memsz;
        uint64_t filesz = ph->p_filesz;
        uint64_t offset = ph->p_offset;
        uint32_t flags = ph->p_flags;

        // map flags
        uint64_t map_flags = PTE_U | PTE_V;
        if (flags & PF_R) map_flags |= PTE_R;
        if (flags & PF_W) map_flags |= PTE_W;
        if (flags & PF_X) map_flags |= PTE_X;

        // 按页对齐加载
        uint64_t start_va = vaddr & ~(PAGE_SIZE - 1);
        uint64_t end_va = (vaddr + memsz + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

        for (uint64_t va = start_va; va < end_va; va += PAGE_SIZE) {
            uintptr_t pa = alloc_frame();
            if (!pa) return -1; // OOM
            // 默认清零
            k_memset((void *)pa, 0, PAGE_SIZE);
            pt_map(&t->user_pt, va, pa, map_flags);

            // 拷贝数据
            // 计算这一页在 segment 里的范围
            // seg 范围: [vaddr, vaddr + memsz)
            // file 范围: [vaddr, vaddr + filesz)  (对应文件偏移 offset)
            
            // 当前页范围: [va, va + PAGE_SIZE)
            
            // 这一页内，有效文件数据的起始/结束
            uint64_t chunk_start = va < vaddr ? vaddr : va;
            uint64_t chunk_end   = (va + PAGE_SIZE) > (vaddr + filesz) ? (vaddr + filesz) : (va + PAGE_SIZE);

            if (chunk_start < chunk_end) {
                uint64_t file_off = offset + (chunk_start - vaddr);
                uint64_t page_off = chunk_start - va;
                size_t copy_len = chunk_end - chunk_start;
                k_memcpy((void *)(pa + page_off), elf_data + file_off, copy_len);
            }
        }
    }

    // 6. 映射用户栈
    // 栈顶 USER_STACK_TOP, 向下增长 USER_STACK_SIZE (mmu.h里定义或者硬编码)
    // 这里硬编码 16KiB
    uintptr_t stack_top = USER_STACK_TOP;
    uintptr_t stack_bottom = stack_top - 0x4000; // 16KB
    for (uintptr_t va = stack_bottom; va < stack_top; va += PAGE_SIZE) {
        uintptr_t pa = alloc_frame();
        if (!pa) return -1;
        pt_map(&t->user_pt, va, pa, PTE_R | PTE_W | PTE_U | PTE_V);
    }

    // 7. 映射 TrapContext
    uintptr_t trap_pa = alloc_frame();
    if (!trap_pa) return -1;
    pt_map(&t->user_pt, TRAP_CONTEXT, trap_pa, PTE_R | PTE_W | PTE_U | PTE_V);
    t->trap_cx = (TrapContext *)trap_pa;

    // 8. 更新 SATP
    t->user_satp = make_satp(&t->user_pt);

    // 9. 初始化 TrapContext
    // 借用 task.c 里的 trap_cx_init 逻辑，但它没暴露出来，我们需要自己填
    // 实际上我们在 task_init 里做过，这里是 exec，所以要重置
    // user_sp = stack_top
    // user_entry = ehdr->e_entry
    
    TrapContext *tf = t->trap_cx;
    // 清零
    for (int i=0; i<32; i++) tf->x[i] = 0;
    
    tf->sepc = ehdr->e_entry;
    tf->x[2] = stack_top; // sp
    
    // sstatus: SPP=0(User), SPIE=1
    uint64_t sstatus = r_sstatus();
    sstatus &= ~(1ULL << 8); // SPP=User
    sstatus |= (1ULL << 5);  // SPIE=1
    tf->sstatus = sstatus;

    tf->kernel_satp = make_satp(get_kernel_pagetable()); // 需要暴露内核页表或者通过函数获取
    tf->kernel_sp   = get_kstack_top(t->pid); // 需要 correct pid
    tf->trap_handler= (uint64_t)trap_handler; // extern

    // 更新 cx (sys_exec 传进来的当前 trap 上下文指针，其实指向的是旧页表里的 trap 页，
    // 但 exec 返回后会 switch 到新页表，所以这里改 t->trap_cx 内容是对的)
    // 
    // 注意：sys_exec 返回时，会从 trap_handler -> __restore。
    // __restore 用的是 sscratch 指向的 trap_cx。
    // 这里的 t->trap_cx 是新分配的物理页在内核空间的直接映射。
    // 
    // 问题是：当前正在运行的 task (就是调用 exec 的这个) 它的 sscratch 指向的是旧的 trap_cx (用户虚地址 TRAP_CONTEXT)。
    // 切换 satp 后，TRAP_CONTEXT 映射到了新的物理页 (trap_pa)。
    // 所以只要我们在新页面的 trap_cx 里填好数据，__restore 就能正确恢复。
    
    return 0;
}
