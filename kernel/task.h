// kernel/task.h
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "trap.h"   // TrapContext
#include "app.h"    // app_num / app_base
#include "mmu.h" 
#include "fs.h"
#define MAX_FD 256  // testsuit dup2 需要 fd=100

typedef struct {
    uint64_t ra;
    uint64_t sp;
    uint64_t s[12];     // s0..s11
} TaskContext;

// 任务状态
typedef enum {
    TASK_UNINIT = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_EXITED,
} TaskStatus;

// 单个任务控制块
typedef struct Task {
    TaskStatus  status;
    TaskContext task_cx;    // S 态内核上下文

        // 新增字段：
    PageTable user_pt;     // 这个任务的用户页表
    uint64_t  user_satp;   // 应用地址空间的 satp token

    TrapContext *trap_cx;  // 内核视角下 TrapContext 的指针（物理地址）
    uintptr_t   kstack_top;// 这个 task 的内核栈顶 VA

    int         pid;          // 本进程 PID
    int         parent_pid;   // 父进程 PID（没有父亲时可设为 -1）
    int         exit_code;    // 退出码
    int         term_sig;     // 若非 0，表示被信号终止（最小实现仅用于 waitpid/WTERMSIG）
    int         pending_sig;  // 最小信号投递：非 0 表示有待处理信号（用于中断阻塞 syscall）

    // 最小 uid/gid 支持（供 LTP set*id/get*id）
    int         uid;
    int         euid;
    int         suid;
    int         gid;
    int         egid;
    int         sgid;

    // umask(2) / personality(2)（最小实现：主要用于跑通 LTP 部分用例）
    uint32_t    umask;
    uint32_t    personality;

    // 当前工作目录（用于 AT_FDCWD 相对路径）；默认设置为“当前正在运行的可执行文件所在目录”
    char        cwd[128];

    // brk 堆顶（sys_brk 返回值）；brk_min 为本进程堆的最小起点（通常是 ELF 段末尾）
    uintptr_t   brk;
    uintptr_t   brk_min;

    // mmap 分配起点
    uintptr_t   mmap_base;

    struct File *fd_table[MAX_FD];
} Task;

// 任务管理器
typedef struct {
    size_t num_app;
    size_t current;         // 当前正在运行的任务 id
    Task   tasks[MAX_APP_NUM];
    int    next_pid;       // 下一次分配的 PID
} TaskManager;

// 全局任务管理器
extern TaskManager TASK_MANAGER;

// 获取当前任务指针
Task *task_current(void);

// 根据 PID 查找任务
Task *task_find_by_pid(int pid);

// 分配一个新的 PID
int alloc_pid(void);

// 找一个空闲 slot（UNINIT 或者 EXITED 复用）
Task *task_alloc_slot(void);

void task_cx_init(TaskContext *tcx, uintptr_t kstack_top);
uintptr_t get_kstack_top(size_t app_id);

// 初始化所有任务：根据 app_num/app_base 填充 TASK_MANAGER
void task_init(PageTable *pt);

// 启动第一个任务（从内核“启动上下文”切到第 0 个任务）
void task_run_first(void);

// 当前任务 yield（sys_yield）
void task_yield_current();

// 当前任务 exit（sys_exit）
void task_exit_current(TrapContext *cx);

// 杀死当前任务（用于处理用户态异常）
void task_kill_current(int sig);

// 获取当前任务的 TrapContext 指针（trap_return 用）
TrapContext *task_current_trap_cx(void);

PageTable *current_user_pagetable(void);
uint64_t   current_user_token(void);
