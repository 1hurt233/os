#include <stdint.h>
#include "app.h"
#include "sbi.h"
#include "trap.h"
#include "csr.h"
#include "mmu.h"  // for load_elf_for_task dependencies
#include "task.h" // for Task definition if needed, though we usually pass Task*
#include "string.h"

// Route-B 需要直接用 lwext4 读取 ELF 文件
#include "ext4.h"

typedef struct {
    struct ext4_file *f;
} Ext4ReaderCtx;

static int ext4_read_at(void *ctx, uint64_t off, void *dst, size_t len);

static void *k_memcpy(void *dst, const void *src, size_t n);

static int ext4_fopen_interp(struct ext4_file *f, const char *interp_path, const char *argv0)
{
    if (!f || !interp_path) return -1;

    if (ext4_fopen(f, interp_path, "r") == 0) {
        return 0;
    }

    const char *prefer = NULL;
    const char *second = NULL;
    if (argv0 && argv0[0] == '/' && argv0[1] != '\0') {
        // Detect "/musl/..." or "/glibc/..."
        if (argv0[1] == 'm' && argv0[2] == 'u' && argv0[3] == 's' &&
            argv0[4] == 'l' && (argv0[5] == '/' || argv0[5] == '\0')) {
            prefer = "/musl";
            second = "/glibc";
        } else if (argv0[1] == 'g' && argv0[2] == 'l' && argv0[3] == 'i' &&
                   argv0[4] == 'b' && argv0[5] == 'c' &&
                   (argv0[6] == '/' || argv0[6] == '\0')) {
            prefer = "/glibc";
            second = "/musl";
        }
    }
    if (!prefer) {
        prefer = "/musl";
        second = "/glibc";
    }

    char alt[200];
    size_t ilen = strlen(interp_path);
    for (int i = 0; i < 2; i++) {
        const char *prefix = (i == 0) ? prefer : second;
        size_t plen = strlen(prefix);
        if (plen + ilen + 1 >= sizeof(alt)) {
            continue;
        }
        k_memcpy(alt, prefix, plen);
        k_memcpy(alt + plen, interp_path, ilen + 1);
        if (ext4_fopen(f, alt, "r") == 0) {
            return 0;
        }
    }

    // musl: ld-musl-*.so.1 通常是 libc.so 的 symlink/hardlink；本镜像里可能只提供 libc.so
    if (interp_path[0] == '/' && interp_path[1] == 'l' &&
        interp_path[2] == 'i' && interp_path[3] == 'b' &&
        interp_path[4] == '/' && interp_path[5] == 'l' &&
        interp_path[6] == 'd' && interp_path[7] == '-' &&
        interp_path[8] == 'm' && interp_path[9] == 'u' &&
        interp_path[10] == 's' && interp_path[11] == 'l') {
        if (ext4_fopen(f, "/musl/lib/libc.so", "r") == 0) {
            return 0;
        }
    }

    return -1;
}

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

// Print a single byte in 2-digit hex (for debugging strings that may contain '\r').
static void k_puthex8(uint8_t x)
{
    const char *hex = "0123456789abcdef";
    k_putc(hex[(x >> 4) & 0xF]);
    k_putc(hex[x & 0xF]);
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
#define PT_INTERP 3
#define PT_PHDR 6
#define PF_X 0x1
#define PF_W 0x2
#define PF_R 0x4

// ----------------------------
// Small helpers
// ----------------------------
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define ROUNDDOWN(x, a) ((x) & ~((a)-1))
#define ROUNDUP(x, a) (((x) + (a)-1) & ~((a)-1))

// minimal auxv types (Linux ABI)
#define AT_NULL   0
#define AT_PHDR   3
#define AT_PHENT  4
#define AT_PHNUM  5
#define AT_BASE   7
#define AT_PAGESZ 6
#define AT_ENTRY  9
#define AT_PLATFORM 15
#define AT_HWCAP    16
#define AT_CLKTCK   17
#define AT_UID    11
#define AT_EUID   12
#define AT_GID    13
#define AT_EGID   14
#define AT_SECURE 23
#define AT_RANDOM  25
#define AT_EXECFN  31

typedef struct {
    uint64_t type;
    uint64_t val;
} AuxvPair;

typedef struct {
    // 读取 [off, off+len) 到 dst，成功返回 0
    int (*read_at)(void *ctx, uint64_t off, void *dst, size_t len);
    uint64_t size;
    void *ctx;
} ElfReader;

// trampoline 的物理位置由链接脚本/汇编导出
extern char strampoline[];

// 把内核缓冲区写到“用户页表映射”的虚拟地址中（可跨页）
static int user_mem_write(PageTable *pt, uintptr_t u_dst, const void *k_src, size_t len)
{
    const uint8_t *src = (const uint8_t *)k_src;
    size_t copied = 0;

    while (copied < len) {
        uintptr_t va = u_dst + copied;
        uintptr_t kva = user_va_to_kva(pt, va);
        if (kva == 0) return -1;

        size_t page_off = va & (PAGE_SIZE - 1);
        size_t chunk = PAGE_SIZE - page_off;
        if (chunk > (len - copied)) chunk = (len - copied);

        k_memcpy((void *)kva, src + copied, chunk);
        copied += chunk;
    }
    return 0;
}

static int push_u64(PageTable *pt, uintptr_t *sp, uint64_t val)
{
    *sp -= sizeof(uint64_t);
    return user_mem_write(pt, *sp, &val, sizeof(uint64_t));
}

// 构造一个最小可用的 Linux 风格用户栈：
//   argc=1, argv[0]=argv0, argv[1]=NULL, envp[0]=NULL, auxv=... AT_NULL
// 返回 new_sp（指向 argc 的位置）。
static int build_init_stack(PageTable *pt, const char *argv0,
                            const AuxvPair *auxv, size_t auxv_cnt,
                            uintptr_t stack_top, uintptr_t *out_sp)
{
    if (!pt || !out_sp) return -1;
    if (!argv0) argv0 = "";

    uintptr_t sp = stack_top;

    // 1) 在栈顶附近放 argv0 / AT_PLATFORM / AT_RANDOM 需要的内容
    // 1.1) random bytes (16 bytes)
    uint8_t rand_bytes[16];
    for (int i = 0; i < 16; i++) {
        // 简单用 entry.S 的地址和 i 混一下，避免全 0
        rand_bytes[i] = (uint8_t)(((uintptr_t)pt >> (i % 8)) ^ (uintptr_t)i);
    }
    sp -= sizeof(rand_bytes);
    sp &= ~0xFULL;
    if (user_mem_write(pt, sp, rand_bytes, sizeof(rand_bytes)) < 0) return -1;
    uintptr_t rand_uaddr = sp;

    // 1.2) platform string
    const char *platform = "riscv64";
    size_t plat_len = strlen(platform) + 1;
    sp -= plat_len;
    sp &= ~0xFULL;
    if (user_mem_write(pt, sp, platform, plat_len) < 0) return -1;
    uintptr_t plat_uaddr = sp;

    // 1.3) argv0 string
    size_t s_len = strlen(argv0) + 1;
    sp -= s_len;
    // 16B 对齐（RISC-V ABI 要求 sp 16 字节对齐）
    sp &= ~0xFULL;

    if (user_mem_write(pt, sp, argv0, s_len) < 0) return -1;
    uintptr_t argv0_uaddr = sp;

    // 1.4) env strings
    uintptr_t env_preload_uaddr = 0;
    uintptr_t env_libpath_uaddr = 0;
    int is_musl = (argv0[0] == '/' && argv0[1] == 'm' && argv0[2] == 'u' &&
                   argv0[3] == 's' && argv0[4] == 'l' && argv0[5] == '/');
    int is_glibc = (argv0[0] == '/' && argv0[1] == 'g' && argv0[2] == 'l' &&
                    argv0[3] == 'i' && argv0[4] == 'b' && argv0[5] == 'c' &&
                    argv0[6] == '/');
    if (is_musl || is_glibc) {
        const char *env_preload = NULL;
        const char *env_libpath = NULL;
        if (is_musl) {
            env_preload = "LD_PRELOAD=/musl/lib/hurtos_sbrkfix.so";
            env_libpath = "LD_LIBRARY_PATH=/musl/lib";
        } else {
            env_libpath = "LD_LIBRARY_PATH=/glibc/lib";
        }

        size_t l2 = strlen(env_libpath) + 1;
        sp -= l2;
        sp &= ~0xFULL;
        if (user_mem_write(pt, sp, env_libpath, l2) < 0) return -1;
        env_libpath_uaddr = sp;

        if (env_preload) {
            size_t l1 = strlen(env_preload) + 1;
            sp -= l1;
            sp &= ~0xFULL;
            if (user_mem_write(pt, sp, env_preload, l1) < 0) return -1;
            env_preload_uaddr = sp;
        }
    }

    int envc = 0;
    if (env_libpath_uaddr) envc++;
    if (env_preload_uaddr) envc++;

    if (envc & 1) {
        sp -= sizeof(uint64_t);
    }

    // 2) 依次 push：auxv、envp、argv、argc（注意：push 是“倒序”构造）
    // auxv 以 AT_NULL 结束：必须保证 AT_NULL 在内存中的 auxv 最后一个条目。
    // 因为 push 是向下增长的，所以要“先 push AT_NULL”，它最终会落在 auxv 末尾。
    // AT_NULL
    if (push_u64(pt, &sp, 0) < 0) return -1;          // val
    if (push_u64(pt, &sp, AT_NULL) < 0) return -1;    // type

    // 常用额外 auxv
    // AT_EXECFN 指向 argv0 的字符串
    if (push_u64(pt, &sp, argv0_uaddr) < 0) return -1;
    if (push_u64(pt, &sp, AT_EXECFN) < 0) return -1;
    // AT_RANDOM 指向 16 bytes
    if (push_u64(pt, &sp, rand_uaddr) < 0) return -1;
    if (push_u64(pt, &sp, AT_RANDOM) < 0) return -1;
    // AT_PLATFORM 指向 platform 字符串
    if (push_u64(pt, &sp, plat_uaddr) < 0) return -1;
    if (push_u64(pt, &sp, AT_PLATFORM) < 0) return -1;

    // 给一个保守的 HWCAP/CLKTCK（glibc/musl 可能会用到，不要求特别准确）
    if (push_u64(pt, &sp, 0) < 0) return -1;
    if (push_u64(pt, &sp, AT_HWCAP) < 0) return -1;
    if (push_u64(pt, &sp, 100) < 0) return -1;
    if (push_u64(pt, &sp, AT_CLKTCK) < 0) return -1;

    // 其余 auxv（顺序并不重要，只要最后是 AT_NULL）
    for (size_t i = 0; i < auxv_cnt; i++) {
        if (push_u64(pt, &sp, auxv[i].val) < 0) return -1;
        if (push_u64(pt, &sp, auxv[i].type) < 0) return -1;
    }

    // envp (LD_PRELOAD/LD_LIBRARY_PATH for musl)
    // envp must end with NULL; keep stack 16B-aligned by pushing 0 or 2 entries.
    if (push_u64(pt, &sp, 0) < 0) return -1; // envp terminator
    if (env_libpath_uaddr) {
        if (push_u64(pt, &sp, env_libpath_uaddr) < 0) return -1;
    }
    if (env_preload_uaddr) {
        if (push_u64(pt, &sp, env_preload_uaddr) < 0) return -1;
    }

    // argv[1] = NULL
    if (push_u64(pt, &sp, 0) < 0) return -1;
    // argv[0] = argv0_uaddr
    if (push_u64(pt, &sp, argv0_uaddr) < 0) return -1;

    // argc = 1
    if (push_u64(pt, &sp, 1) < 0) return -1;

    *out_sp = sp;
    return 0;
}

// ----------------------------
// PT_INTERP (dynamic executable) support
// ----------------------------

// Use a fixed, high enough base for the ELF interpreter (ld.so).
#define INTERP_BASE 0x20000000UL

static int elf_read_interp_path(ElfReader *rd, const Elf64_Ehdr *ehdr,
                                char *out, size_t out_cap)
{
    if (!rd || !ehdr || !out || out_cap == 0) return -1;
    out[0] = '\0';

    for (int i = 0; i < ehdr->e_phnum; i++) {
        Elf64_Phdr ph;
        uint64_t ph_off = ehdr->e_phoff + (uint64_t)i * (uint64_t)ehdr->e_phentsize;
        if (rd->read_at(rd->ctx, ph_off, &ph, sizeof(ph)) < 0) return -1;
        if (ph.p_type != PT_INTERP) continue;
        if (ph.p_filesz == 0 || ph.p_filesz >= out_cap) return -1;
        if (ph.p_offset + ph.p_filesz > rd->size) return -1;
        if (rd->read_at(rd->ctx, ph.p_offset, out, (size_t)ph.p_filesz) < 0) return -1;
        out[out_cap - 1] = '\0';
        return 0;
    }
    return -1;
}

static int elf_scan_vaddr_range(ElfReader *rd, const Elf64_Ehdr *ehdr,
                                uintptr_t *out_min_vaddr_page,
                                uintptr_t *out_max_vaddr)
{
    if (!rd || !ehdr || !out_min_vaddr_page || !out_max_vaddr) return -1;
    uintptr_t min_vaddr = (uintptr_t)-1;
    uintptr_t max_vaddr = 0;

    for (int i = 0; i < ehdr->e_phnum; i++) {
        Elf64_Phdr ph;
        uint64_t ph_off = ehdr->e_phoff + (uint64_t)i * (uint64_t)ehdr->e_phentsize;
        if (rd->read_at(rd->ctx, ph_off, &ph, sizeof(ph)) < 0) return -1;
        if (ph.p_type != PT_LOAD || ph.p_memsz == 0) continue;

        if ((uintptr_t)ph.p_vaddr < min_vaddr) min_vaddr = (uintptr_t)ph.p_vaddr;
        uintptr_t end = (uintptr_t)(ph.p_vaddr + ph.p_memsz);
        if (end > max_vaddr) max_vaddr = end;
    }

    if (min_vaddr == (uintptr_t)-1) return -1;

    *out_min_vaddr_page = (uintptr_t)ROUNDDOWN(min_vaddr, PAGE_SIZE);
    *out_max_vaddr = max_vaddr;
    return 0;
}

static int elf_map_load_segments(PageTable *pt, ElfReader *rd, const Elf64_Ehdr *ehdr,
                                 uintptr_t load_bias, uintptr_t *io_max_end)
{
    if (!pt || !rd || !ehdr) return -1;
    if (io_max_end) *io_max_end = 0;

    for (int i = 0; i < ehdr->e_phnum; i++) {
        Elf64_Phdr ph;
        uint64_t ph_off = ehdr->e_phoff + (uint64_t)i * (uint64_t)ehdr->e_phentsize;
        if (rd->read_at(rd->ctx, ph_off, &ph, sizeof(ph)) < 0) return -1;

        if (ph.p_type != PT_LOAD) continue;
        if (ph.p_memsz == 0) continue;
        if (ph.p_offset + ph.p_filesz > rd->size) return -1;

        uint64_t vaddr  = ph.p_vaddr;
        uint64_t memsz  = ph.p_memsz;
        uint64_t filesz = ph.p_filesz;
        uint64_t offset = ph.p_offset;
        uint32_t flags  = ph.p_flags;

        uintptr_t seg_end = (uintptr_t)(load_bias + vaddr + memsz);
        if (io_max_end && seg_end > *io_max_end) *io_max_end = seg_end;

        uint64_t map_flags = PTE_U;
        if (flags & PF_R) map_flags |= PTE_R;
        if (flags & PF_W) map_flags |= PTE_W;
        if (flags & PF_X) map_flags |= PTE_X;

        uintptr_t start_va = (uintptr_t)ROUNDDOWN(load_bias + vaddr, PAGE_SIZE);
        uintptr_t end_va   = (uintptr_t)ROUNDUP(load_bias + vaddr + memsz, PAGE_SIZE);

        for (uintptr_t va = start_va; va < end_va; va += PAGE_SIZE) {
            uintptr_t pa = alloc_frame();
            if (!pa) return -1;
            pt_map(pt, va, pa, map_flags);

            uintptr_t seg_vaddr = (uintptr_t)(load_bias + vaddr);
            uintptr_t file_end  = seg_vaddr + (uintptr_t)filesz;
            uintptr_t chunk_start = MAX(seg_vaddr, va);
            uintptr_t chunk_end   = MIN(file_end, va + PAGE_SIZE);
            if (chunk_start < chunk_end) {
                uint64_t n = (uint64_t)(chunk_end - chunk_start);
                uint64_t file_off = offset + (uint64_t)(chunk_start - seg_vaddr);
                uint64_t page_off = (uint64_t)(chunk_start - va);
                if (rd->read_at(rd->ctx, file_off, (void *)(pa + page_off), (size_t)n) < 0) {
                    return -1;
                }
            }
        }
    }
    return 0;
}

// ----------------------------
// Generic ELF loader (Route-B core): 通过 reader 按段装载
// ----------------------------
static int load_elf_for_task_with_reader(Task *t, ElfReader *rd,
                                         const char *argv0, TrapContext *old_cx)
{

    if (!t || !rd || !rd->read_at) {
        return -1;
    }

    // 先保存旧的 kernel_sp：old_cx 位于旧 trap 页里，后面 destroy 旧页表会把它 free 掉
    uintptr_t saved_ksp = 0;
    if (old_cx) saved_ksp = old_cx->kernel_sp;
    else if (t->kstack_top) saved_ksp = t->kstack_top;

    // 1) 读 ELF Header
    Elf64_Ehdr ehdr;
    if (rd->read_at(rd->ctx, 0, &ehdr, sizeof(ehdr)) < 0) {
        k_puts("elf read error!\n");
        return -1;
    }

//     k_puts("ELF magic: ");
// k_puthex8(ehdr.e_ident[0]); k_putc(' ');
// k_puthex8(ehdr.e_ident[1]); k_putc(' ');
// k_puthex8(ehdr.e_ident[2]); k_putc(' ');
// k_puthex8(ehdr.e_ident[3]); k_putc('\n');

// k_puts("e_machine="); k_puthex(ehdr.e_machine);
// k_puts(" e_phentsize="); k_puthex(ehdr.e_phentsize);
// k_puts(" e_phnum="); k_puthex(ehdr.e_phnum);
// k_puts(" file_size="); k_puthex(rd->size);
// k_putc('\n');

    if (ehdr.e_ident[0] != 0x7f || ehdr.e_ident[1] != 'E' ||
        ehdr.e_ident[2] != 'L'  || ehdr.e_ident[3] != 'F') {
        return -1;
    }
    // 基本 sanity check
    if (ehdr.e_phentsize != sizeof(Elf64_Phdr)) {
        // 不严格拒绝也行，但 OSComp 测例通常就是标准大小
        return -1;
    }
    if (ehdr.e_phoff + (uint64_t)ehdr.e_phnum * (uint64_t)ehdr.e_phentsize > rd->size) {
        return -1;
    }

    // Detect PT_INTERP (dynamic executable)
    char interp_path[128];
    int has_interp = (elf_read_interp_path(rd, &ehdr, interp_path, sizeof(interp_path)) == 0);

    // 2) 销毁旧页表
    if (t->user_satp) {
        user_pagetable_destroy(&t->user_pt);
        t->user_satp = 0;
        t->user_pt.root_ppn = 0;
        t->trap_cx = NULL;
    }

    // 3) 创建新页表根
    uintptr_t root_pa = alloc_frame();
    if (!root_pa) return -1;
    k_memset((void *)root_pa, 0, PAGE_SIZE);
    t->user_pt.root_ppn = root_pa >> 12;

    // 4) 映射 trampoline
    uintptr_t tramp_pa = (uintptr_t)strampoline & ~(PAGE_SIZE - 1);
    pt_map(&t->user_pt, TRAMPOLINE, tramp_pa, PTE_R | PTE_X);

    // 5) 加载主程序（ET_DYN 默认放到 USER_CODE_START 位置，避免映射到 0）
    uintptr_t prog_min_vaddr_page = 0;
    uintptr_t prog_max_vaddr = 0;
    if (elf_scan_vaddr_range(rd, &ehdr, &prog_min_vaddr_page, &prog_max_vaddr) < 0) {
        return -1;
    }

    uintptr_t prog_load_bias = 0;
    if (ehdr.e_type != 2 /* ET_EXEC */) {
        // ET_DYN/PIE: relocate to USER_CODE_START by default
        uintptr_t prog_base = USER_CODE_START;
        prog_load_bias = prog_base - prog_min_vaddr_page;
    }

    uintptr_t max_end = 0;
    if (elf_map_load_segments(&t->user_pt, rd, &ehdr, prog_load_bias, &max_end) < 0) {
        return -1;
    }

    // 5.1) 如果有 interpreter，再加载 interpreter 到固定高地址
    uintptr_t interp_load_bias = 0;
    uint64_t interp_entry = 0;
    if (has_interp) {
        struct ext4_file ifile;
        k_memset(&ifile, 0, sizeof(ifile));
        if (ext4_fopen_interp(&ifile, interp_path, argv0) != 0) {
            k_puts("interp open failed: ");
            k_puts(interp_path);
            k_putc('\n');
            return -1;
        }

        uint64_t isz = ext4_fsize(&ifile);
        Ext4ReaderCtx ix = { .f = &ifile };
        ElfReader ird = { .read_at = ext4_read_at, .size = isz, .ctx = &ix };

        Elf64_Ehdr iehdr;
        if (ird.read_at(ird.ctx, 0, &iehdr, sizeof(iehdr)) < 0) {
            ext4_fclose(&ifile);
            return -1;
        }
        if (iehdr.e_ident[0] != 0x7f || iehdr.e_ident[1] != 'E' ||
            iehdr.e_ident[2] != 'L'  || iehdr.e_ident[3] != 'F') {
            ext4_fclose(&ifile);
            return -1;
        }

        uintptr_t imin_page = 0, imax = 0;
        if (elf_scan_vaddr_range(&ird, &iehdr, &imin_page, &imax) < 0) {
            ext4_fclose(&ifile);
            return -1;
        }
        interp_load_bias = INTERP_BASE - imin_page;
        if (elf_map_load_segments(&t->user_pt, &ird, &iehdr, interp_load_bias, NULL) < 0) {
            ext4_fclose(&ifile);
            return -1;
        }

        interp_entry = (uint64_t)(interp_load_bias + iehdr.e_entry);
        ext4_fclose(&ifile);
    }

    // 初始化 brk：默认堆顶从程序数据段末尾开始
    uintptr_t stack_bottom = USER_STACK_TOP - USER_STACK_SIZE;
    if (max_end >= stack_bottom) {
        // 理论上不应发生，兜底避免堆/栈重叠
        max_end = (stack_bottom > 0) ? (stack_bottom - 1) : 0;
    }
    t->brk_min = max_end;
    t->brk = max_end;
    t->mmap_base = 0x40000000UL;

    // 6) 映射用户栈（使用 mmu.h 的统一常量）
    uintptr_t stack_top = USER_STACK_TOP;
    stack_bottom = stack_top - USER_STACK_SIZE;
    for (uintptr_t va = stack_bottom; va < stack_top; va += PAGE_SIZE) {
        uintptr_t pa = alloc_frame();
        if (!pa) return -1;
        pt_map(&t->user_pt, va, pa, PTE_R | PTE_W | PTE_U);
    }

    // 7) 映射 TrapContext
    uintptr_t trap_pa = alloc_frame();
    if (!trap_pa) return -1;
    pt_map(&t->user_pt, TRAP_CONTEXT, trap_pa, PTE_R | PTE_W | PTE_U);
    t->trap_cx = (TrapContext *)trap_pa;

    // 8) 更新 SATP
    t->user_satp = make_satp(&t->user_pt);

    // 9) 构造初始用户栈（argc/argv/envp/auxv）
    // 计算 AT_PHDR（如果程序头表落在某个 LOAD 段里）
    uint64_t phdr_va = 0;
    // 额外遍历一次 phdr：找到覆盖 e_phoff 的 PT_LOAD 段
    for (int i = 0; i < ehdr.e_phnum; i++) {
        Elf64_Phdr ph;
        uint64_t ph_off = ehdr.e_phoff + (uint64_t)i * (uint64_t)ehdr.e_phentsize;
        if (rd->read_at(rd->ctx, ph_off, &ph, sizeof(ph)) < 0) return -1;

        if (ph.p_type == PT_PHDR && phdr_va == 0) {
            phdr_va = ph.p_vaddr;
        }
        if (ph.p_type != PT_LOAD) continue;

        uint64_t ph_tbl_file_off = ehdr.e_phoff;
        uint64_t ph_tbl_file_end = ehdr.e_phoff + (uint64_t)ehdr.e_phnum * sizeof(Elf64_Phdr);
        uint64_t seg_file_off = ph.p_offset;
        uint64_t seg_file_end = ph.p_offset + ph.p_filesz;

        if (phdr_va == 0 &&
            seg_file_off <= ph_tbl_file_off && ph_tbl_file_end <= seg_file_end) {
            phdr_va = ph.p_vaddr + (ph_tbl_file_off - ph.p_offset);
        }
    }

    // auxv：尽量提供最常用的一些字段，增强对 musl/glibc 启动代码的兼容性
    AuxvPair auxv[24];
    size_t auxc = 0;
    if (phdr_va) {
        auxv[auxc++] = (AuxvPair){ .type = AT_PHDR, .val = (uint64_t)(prog_load_bias + phdr_va) };
    }
    auxv[auxc++] = (AuxvPair){ .type = AT_PHENT, .val = sizeof(Elf64_Phdr) };
    auxv[auxc++] = (AuxvPair){ .type = AT_PHNUM, .val = ehdr.e_phnum };
    auxv[auxc++] = (AuxvPair){ .type = AT_PAGESZ, .val = PAGE_SIZE };
    auxv[auxc++] = (AuxvPair){ .type = AT_ENTRY, .val = (uint64_t)(prog_load_bias + ehdr.e_entry) };
    auxv[auxc++] = (AuxvPair){ .type = AT_UID, .val = 0 };
    auxv[auxc++] = (AuxvPair){ .type = AT_EUID, .val = 0 };
    auxv[auxc++] = (AuxvPair){ .type = AT_GID, .val = 0 };
    auxv[auxc++] = (AuxvPair){ .type = AT_EGID, .val = 0 };
    auxv[auxc++] = (AuxvPair){ .type = AT_SECURE, .val = 0 };
    if (has_interp) {
        auxv[auxc++] = (AuxvPair){ .type = AT_BASE, .val = (uint64_t)interp_load_bias };
    }

    uintptr_t user_sp = 0;
    if (build_init_stack(&t->user_pt, argv0, auxv, auxc, stack_top, &user_sp) < 0) {
        return -1;
    }

    // 10) 初始化 TrapContext
    TrapContext *tf = t->trap_cx;
    for (int i = 0; i < 32; i++) tf->x[i] = 0;

    tf->sepc = has_interp ? interp_entry : (uint64_t)(prog_load_bias + ehdr.e_entry);
    tf->x[2] = user_sp;           // sp
    tf->x[10] = 1;                // a0 = argc (可选，兼容部分自制运行时)
    tf->x[11] = user_sp + 8;      // a1 = argv (可选)

    // sstatus: SPP=U, SPIE=1
    uint64_t sstatus = r_sstatus();
    sstatus &= ~(1ULL << 8);
    sstatus |= (1ULL << 5);
    tf->sstatus = sstatus;

    tf->kernel_satp  = make_satp(get_kernel_pagetable());
    tf->kernel_sp    = saved_ksp;
    tf->trap_handler = (uint64_t)trap_handler;

    // 刷新指令缓存，防止取到旧指令
    __asm__ volatile("fence.i" ::: "memory");

    return 0;
}

// ----------------------------
// Reader backends
// ----------------------------
typedef struct {
    const uint8_t *data;
    size_t size;
} MemReaderCtx;

static int mem_read_at(void *ctx, uint64_t off, void *dst, size_t len)
{
    MemReaderCtx *m = (MemReaderCtx *)ctx;
    if (!m || !dst) return -1;
    if (off + (uint64_t)len > (uint64_t)m->size) return -1;
    k_memcpy(dst, m->data + off, len);
    return 0;
}

static int ext4_read_at(void *ctx, uint64_t off, void *dst, size_t len)
{
    Ext4ReaderCtx *x = (Ext4ReaderCtx *)ctx;
    if (!x || !x->f || !dst) return -1;

    if (ext4_fseek(x->f, (long)off, SEEK_SET) != 0) return -1;

    size_t done = 0;
    while (done < len) {
        size_t rcnt = 0;
        int rc = ext4_fread(x->f, (uint8_t *)dst + done, len - done, &rcnt);
        if (rc != 0) return -1;
        if (rcnt == 0) return -1;
        done += rcnt;
    }
    return 0;
}

int load_elf_for_task(Task *t, const uint8_t *elf_data, size_t elf_size, TrapContext *old_cx)
{
    MemReaderCtx m = { .data = elf_data, .size = elf_size };
    ElfReader rd = { .read_at = mem_read_at, .size = elf_size, .ctx = &m };
    return load_elf_for_task_with_reader(t, &rd, "(mem)", old_cx);
}

int load_elf_for_task_from_ext4(Task *t, const char *path, TrapContext *old_cx)
{
    if (!t || !path) return -1;

    struct ext4_file file;
    k_memset(&file, 0, sizeof(file));
    int rc = ext4_fopen(&file, path, "r");
    if (rc != 0) {
        k_puts("ext4_fopen failed rc=");
        k_puthex((uintptr_t)rc);
        k_puts(" path=");
        k_puts(path);
        k_putc('\n');

        // Extra debugging: print raw bytes of the path.
        // This helps catch cases like "/musl/hello\r".
        k_puts("path bytes:");
        for (int i = 0; i < 64 && path[i] != '\0'; i++) {
            k_putc(' ');
            k_puthex8((uint8_t)path[i]);
        }
        k_putc('\n');
        return -1;
    }

    uint64_t sz = ext4_fsize(&file);
    Ext4ReaderCtx x = { .f = &file };
    ElfReader rd = { .read_at = ext4_read_at, .size = sz, .ctx = &x };

    int ret = load_elf_for_task_with_reader(t, &rd, path, old_cx);

    ext4_fclose(&file);
    return ret;
}
