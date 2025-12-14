// kernel/task.c
#include "task.h"
#include "csr.h"
#include "sbi.h"
#include "mmu.h"
#include "fs.h"
#include "app.h" // load_elf_for_task

static void task_set_cwd(Task *t, const char *cwd)
{
    if (!t) return;
    // 默认值：根目录
    const char *src = (cwd && cwd[0]) ? cwd : "/";
    size_t i = 0;
    for (; i + 1 < sizeof(t->cwd) && src[i] != '\0'; i++) {
        t->cwd[i] = src[i];
    }
    t->cwd[i] = '\0';
}

// 每个任务的内核栈大小
#define KSTACK_SIZE  0x4000UL        // 16 KiB
#define USTACK_SIZE 0x4000UL  // 16KiB


TaskManager TASK_MANAGER;

// 分配 PID
int alloc_pid(void) {
    return TASK_MANAGER.next_pid++;
}

// 获取当前任务指针
Task *task_current(void) {
    return &TASK_MANAGER.tasks[TASK_MANAGER.current];
}

// 根据 PID 查找任务
Task *task_find_by_pid(int pid) {
    for (size_t i = 0; i < TASK_MANAGER.num_app; i++) {
        if (TASK_MANAGER.tasks[i].status != TASK_UNINIT &&
            TASK_MANAGER.tasks[i].pid == pid) {
            return &TASK_MANAGER.tasks[i];
        }
    }
    return NULL;
}

Task *task_alloc_slot(void) {
    for (size_t i = 0; i < MAX_APP_NUM; i++) {
        Task *t = &TASK_MANAGER.tasks[i];
        if (t->status == TASK_UNINIT || t->status == TASK_EXITED) {
            // 如果复用的是一个之前从来没用过的高位 slot，
            // 更新一下 num_app，让调度器和查找函数都能遍历到它
            if (i >= TASK_MANAGER.num_app) {
                TASK_MANAGER.num_app = i + 1;
            }
            t->status = TASK_UNINIT;   // 统一成“未初始化”，上层会重新设成 READY
            return t;
        }
    }
    // 一个空位都找不到，说明真的同时存在了 MAX_APP_NUM 个活跃/僵尸任务
    return NULL;
}

// 为每个任务分配一个内核栈
static uint8_t KSTACK[MAX_APP_NUM][KSTACK_SIZE];


// __switch 和 __restore 来自汇编
extern void __switch(TaskContext *current, TaskContext *next);
extern void __restore();

extern void trap_handler();
// 初始化某个任务的 TrapContext
static void trap_cx_init(TrapContext *cx, uintptr_t entry , uintptr_t user_sp ,PageTable *pt , uintptr_t kstack_top)
{
    // 所有寄存器先清零
    for (int i = 0; i < 32; i++) {
        cx->x[i] = 0;
    }

    cx->x[2] = user_sp;

    // sepc = 用户程序入口
    cx->sepc = entry;

    // sstatus: SPP=U, SPIE=1
    uint64_t sstatus = r_sstatus();
    // 清 SPP 位（bit 8 -> U）
    sstatus &= ~(1ULL << 8);
    // 设置 SPIE（bit 5）=1
    sstatus |= (1ULL << 5);
    cx->sstatus = sstatus;

    cx->kernel_satp = make_satp(pt);
    cx->trap_handler = (uint64_t)trap_handler;
    cx->kernel_sp = kstack_top ;
}

// trap_return：从当前任务的 TrapContext 回到 U 模式

extern char strampoline[];
// 初始化单个任务的 TaskContext（S 态上下文）
void task_cx_init(TaskContext *tcx, uintptr_t kstack_top)
{
   

    tcx->ra = (uintptr_t)trap_return;    // __switch 切到它时，ret -> __restore 
    tcx->sp = kstack_top;
    for (int i = 0; i < 12; i++) {
        tcx->s[i] = 0;
    }
}

uintptr_t get_kstack_top(size_t app_id) {
    return (uintptr_t)&KSTACK[app_id][0] + KSTACK_SIZE;
}

// 查找下一个 READY 的任务（简单 Round-Robin）
static int find_next_task(void)
{
    size_t n = TASK_MANAGER.num_app;
    if (n == 0) return -1;

    size_t curr = TASK_MANAGER.current;
    for (size_t offset = 1; offset <= n; offset++) {
        size_t i = (curr + offset) % n;
        if (TASK_MANAGER.tasks[i].status == TASK_READY) {
            return (int)i;
        }
    }
    return -1;  // 没有 READY 任务
}

// 对外接口：初始化所有任务
void task_init(PageTable *kernelpt)
{
    // 只初始化第 0 个应用 (initproc)
    TASK_MANAGER.num_app = 1;
    TASK_MANAGER.current = 0;
    TASK_MANAGER.next_pid = 1; // PID 从 1 开始

    for (size_t i = 0; i < MAX_APP_NUM; i++) {
        TASK_MANAGER.tasks[i].status = TASK_UNINIT;
    }

    // 初始化第 0 个任务
    Task *t = &TASK_MANAGER.tasks[0];
    t->status = TASK_READY;

    t->pid        = alloc_pid();
    t->parent_pid = -1;       // 初始 app 暂时认为没有父进程
    t->exit_code  = 0;
    task_set_cwd(t, "/");
    t->brk = 0;
    t->brk_min = 0;
    t->mmap_base = 0x40000000UL;

    // 使用 load_elf_for_task 初始化 initproc
    // 0 号 app 是 ch5b_initproc
    const uint8_t *elf_data = app_get_data(0);
    size_t elf_size = app_get_size(0);
    
    // 初始化 TrapContext 指针为 NULL，load_elf 会分配
    t->trap_cx = NULL;
    t->user_satp = 0;
    t->user_pt.root_ppn = 0;

    if (load_elf_for_task(t, elf_data, elf_size, NULL) < 0) {
        k_puts("[kernel] failed to load initproc!\n");
        while(1);
    }

    // user_pagetable_build(0, &t->user_pt, &t->trap_cx, &t->user_satp);
    // uintptr_t user_entry = 0x00400000;
    // uintptr_t user_sp = 0x00800000;
    // uintptr_t kstack_top = (uintptr_t)&KSTACK[0][0] + KSTACK_SIZE;
    // trap_cx_init(t->trap_cx, user_entry , user_sp , kernelpt , kstack_top);
    
    // load_elf_for_task 已经设置了 user_satp, trap_cx (包括 sepc, sp)
    // 但它可能没设置 kernel_sp (因为它需要 tid/pid 来计算 kstack)
    // 检查 load_elf_for_task 实现：
    // tf->kernel_sp   = get_kstack_top(t->pid); // 需要 correct pid
    // 这里的 pid 已经分配了。
    // 但是 t->pid 是多少？ alloc_pid() 返回 1?
    // get_kstack_top 是基于 index 的？
    // check task.c: uintptr_t get_kstack_top(size_t app_id)
    // 这里传入的是 app_id (index in tasks array) 还是 pid?
    // task_alloc_slot 逻辑里 tasks[i] 对应 index i。
    // 这里的 t 是 &TASK_MANAGER.tasks[0]。 index=0。
    // get_kstack_top(0) 是正确的。
    
    // 但是 load_elf_for_task 里用的是 t->pid?
    // 让检查 app.c 里的 load_elf_for_task 实现。
    // load_elf_for_task 已经设置了 kernel_sp 吗？
    // app.c: tf->kernel_sp   = get_kstack_top(t->pid);
    // 这里的 t->pid 是 1。
    // get_kstack_top 期望的是 index 吗？
    // check:
    // uintptr_t get_kstack_top(size_t app_id) { return (uintptr_t)&KSTACK[app_id][0] + KSTACK_SIZE; }
    // 它用 app_id 作为数组索引。
    // 如果 PID != app_id，那就有问题。
    // 在 task_init 里，Task 0 的 PID 是 1。 get_kstack_top(1) 返回 Task 1 的栈。
    // 但 initproc 放在 tasks[0]。它应该用 KSTACK[0]。
    // 所以 load_elf_for_task 里的逻辑有潜在 bug，它假设 pid == index？
    
    // 我们需要修正 load_elf_for_task 或者在这里修正。
    // 最好在这里手动修正一下，或者让 load_elf 接受 kstack_top 参数。
    // 简单起见，手动修正：
    uintptr_t kstack_top = (uintptr_t)&KSTACK[0][0] + KSTACK_SIZE;
    t->trap_cx->kernel_sp = kstack_top;
    t->kstack_top = kstack_top;
    
    task_cx_init(&t->task_cx, kstack_top);

        // 初始化文件描述符表
        //initproc 一启动就有 0/1/2 这三个 fd 可用；
        //以后它 fork 出来的子进程会通过 task_dup_fd_table 继承这三个 fd
    for (int i = 0; i < MAX_FD; i++) {
        t->fd_table[i] = NULL;
    }
    t->fd_table[0] = file_new_stdin();
    t->fd_table[1] = file_new_stdout();
    t->fd_table[2] = file_new_stdout();   // 暂时 stderr = stdout

    k_puts("[kernel] task_init done\n");
}

// 对外接口：第一次运行任务（从启动内核上下文切换到任务 0）
void task_run_first(void)
{
    if (TASK_MANAGER.num_app == 0) {
        k_puts("[kernel] no apps, shutdown\n");
        sbi_shutdown();
        while (1) {}
    }

    size_t first = 0;
    TASK_MANAGER.current = first;
    TASK_MANAGER.tasks[first].status = TASK_RUNNING;

    // 构造一个“假 current”，防止覆盖别的东西
    // TaskContext dummy = {0};

    k_puts("[kernel] run_first_task -> task 0\n");

    // __switch(&dummy, &TASK_MANAGER.tasks[first].task_cx);
    trap_return();

    // 理论上不会回来
    k_puts("[kernel] ERROR: task_run_first returned\n");
    while (1) {}
}

// 当前任务 yield：保存 U 态上下文，然后切换到下一个 READY 任务
void task_yield_current()
{
    size_t curr = TASK_MANAGER.current;
    Task *t_curr = &TASK_MANAGER.tasks[curr];



    // 标记为 READY
    t_curr->status = TASK_READY;

    int next = find_next_task();
    if (next < 0) {
        // 没有其他 READY 的任务，就继续当前
        t_curr->status = TASK_RUNNING;
        return;
    }
    // k_puts("switch to app:");
    // k_puthex(next);
    // k_puts("\n");
    Task *t_next = &TASK_MANAGER.tasks[next];

    TASK_MANAGER.current = (size_t)next;
    t_next->status = TASK_RUNNING;

    __switch(&t_curr->task_cx, &t_next->task_cx);
    // 返回时，已经是“被切回来”的那个任务了
}

// 当前任务 exit：保存 U 态上下文，然后切到下一个 READY 任务，没有则关机
void task_exit_current(TrapContext *cx)
{
    size_t curr = TASK_MANAGER.current;
    Task *t_curr = &TASK_MANAGER.tasks[curr];

    // 获取退出码 (a0)
    int code = (int)cx->x[10];
    t_curr->exit_code = code;

    // 回收这个进程的用户页表和物理页帧
    user_pagetable_destroy(&t_curr->user_pt);
    t_curr->user_satp = 0;
    t_curr->trap_cx   = NULL;

    //回收fd_table
    task_close_all_files(t_curr);

    // 标记为 EXITED，等待父进程 waitpid 收尸
    t_curr->status = TASK_EXITED;

    int next = find_next_task();
    if (next < 0) {
        k_puts("[kernel] All applications completed. Shutdown.\n");
        sbi_shutdown();
        while (1) {}
    }

    Task *t_next = &TASK_MANAGER.tasks[next];

    TASK_MANAGER.current = (size_t)next;
    t_next->status = TASK_RUNNING;

    __switch(&t_curr->task_cx, &t_next->task_cx);

    // 理论上不会回来
    k_puts("[kernel] ERROR: task_exit_current returned\n");
    while (1) {}
}

TrapContext *task_current_trap_cx(void){
    return TASK_MANAGER.tasks[TASK_MANAGER.current].trap_cx;
}

// task.c
extern TaskManager TASK_MANAGER;

PageTable *current_user_pagetable(void)
{
    return &TASK_MANAGER.tasks[TASK_MANAGER.current].user_pt;
}

uint64_t current_user_token(void)
{
    return TASK_MANAGER.tasks[TASK_MANAGER.current].user_satp;
}
