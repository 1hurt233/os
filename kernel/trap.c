// kernel/trap.c
#include "trap.h"
#include "csr.h"
#include "sbi.h"
#include "app.h"
#include "task.h"
#include "timer.h"
#include "syscall.h"
#include "fs.h"



extern void __alltraps(void); //从汇编导入__alltraps地址
extern void __restore(void);

void trap_init(void)
{
    // stvec 设置为 __alltraps 的地址（direct 模式） stvec  控制 Trap 处理代码的入口地址
    w_stvec((uint64_t)__alltraps);

    // 内核栈指针已经在 entry.S 里设置好了，这里可以先把 sscratch 置 0
    w_sscratch(0);

    k_puts("[trap] stvec set\n");


     // 打开 S 模式访问 U 页的权限（SUM 位，bit 18）
    uint64_t sstatus = r_sstatus();
    sstatus |= (1UL << 18);   // SUM = 1
    w_sstatus(sstatus);
}


void enable_timer_interrupt(void)
{
    uint64_t sie = r_sie();
    // STIE = bit 5
    sie |= (1UL << 5);
    w_sie(sie);
}

extern char strampoline[];

void trap_return() {

    uintptr_t user_satp = current_user_token();
    uintptr_t trap_cx_va = TRAP_CONTEXT;      // app 页里的 trap context VA
    // 计算 trampoline 里的 __restore 虚拟地址
    uintptr_t restore_va =  TRAMPOLINE  + (uintptr_t)__restore - (uintptr_t)strampoline;

    // 用裸汇编：
    asm volatile(
        "mv a0, %1\n"      // a0 = trap_cx_va
        "mv a1, %2\n"      // a1 = user_satp
        "fence.i\n"
        "jr %0\n"          // 跳到 trampoline 里的 __restore
        :
        : "r"(restore_va), // %0
          "r"(trap_cx_va), // %1
          "r"(user_satp)   // %2
        : "a0", "a1", "memory"
    );
}

void trap_handler(void)
{

    TrapContext *cx = task_current_trap_cx(); 


    uint64_t scause = r_scause(); //scause 描述 Trap 的原因
    uint64_t stval  = r_stval();  //stval  给出 Trap 附加信息
    uint64_t sepc   = cx->sepc;
    uint64_t cause_code = scause & ((1ULL << 63) - 1);
    int is_interrupt = (scause >> 63) != 0;


        // 1. S 模式时钟中断：中断 = 1, code = 5
    if (is_interrupt && cause_code == 5) {
        // 每次中断都设定下一次时间
        set_next_trigger();

        // 抢占当前任务，切换到下一个 READY 任务
        task_yield_current();

        // 注意：task_yield_current 内部会 __switch 到下一个任务，
        // 然后通过 __restore 直接回到用户态，不会再回到这里。
    }else if (!is_interrupt && cause_code == 8) {  // 8: Env call from U-mode
        // 下一条指令
        cx->sepc += 4;

        uint64_t syscall_id = cx->x[17];     // a7

        switch (syscall_id) {
        case SYSCALL_DUP: {
            int oldfd = (int)cx->x[10];
            cx->x[10] = sys_dup(oldfd);
            break;
        }
        case SYSCALL_DUP3: {
            int oldfd = (int)cx->x[10];
            int newfd = (int)cx->x[11];
            int flags = (int)cx->x[12];
            cx->x[10] = sys_dup3(oldfd, newfd, flags);
            break;
        }
        case SYSCALL_GETCWD: {
            uint64_t buf_u  = cx->x[10];
            uint64_t size_u = cx->x[11];
            cx->x[10] = sys_getcwd(buf_u, size_u);
            break;
        }
        case SYSCALL_CHDIR: {
            uint64_t path_u = cx->x[10];
            cx->x[10] = sys_chdir(path_u);
            break;
        }
        case SYSCALL_MKDIRAT: {
            int64_t  dirfd  = (int64_t)cx->x[10];
            uint64_t path_u = cx->x[11];
            uint64_t mode   = cx->x[12];
            cx->x[10] = sys_mkdirat(dirfd, path_u, mode);
            break;
        }
        case SYSCALL_WRITE: {
            uint64_t fd  = cx->x[10];
            uint64_t buf = cx->x[11];
            uint64_t len = cx->x[12];
            cx->x[10] = sys_write(fd, buf, len);
            break;
        }
        case SYSCALL_OPENAT: {
            int64_t  dirfd = (int64_t)cx->x[10];
            uint64_t path  = cx->x[11];
            uint64_t flags = cx->x[12];
            uint64_t mode  = cx->x[13];
            cx->x[10] = sys_openat(dirfd, path, flags, mode);
            break;
        }
        case SYSCALL_CLOSE: {
            uint64_t fd = cx->x[10];
            cx->x[10] = sys_close(fd);
            break;
        }
        case SYSCALL_READ: {
            uint64_t fd  = cx->x[10];
            uint64_t buf = cx->x[11];
            uint64_t len = cx->x[12];
            cx->x[10] = sys_read(fd, buf, len);
            break;
        }
        case SYSCALL_NANOSLEEP: {
            uint64_t req_u = cx->x[10];
            uint64_t rem_u = cx->x[11];
            cx->x[10] = sys_nanosleep(req_u, rem_u);
            break;
        }
        case SYSCALL_UMOUNT2: {
            uint64_t dir_u = cx->x[10];
            uint64_t flags = cx->x[11];
            cx->x[10] = sys_umount2(dir_u, flags);
            break;
        }
        case SYSCALL_MOUNT: {
            uint64_t dev_u    = cx->x[10];
            uint64_t dir_u    = cx->x[11];
            uint64_t fstype_u = cx->x[12];
            uint64_t flags    = cx->x[13];
            uint64_t data_u   = cx->x[14];
            cx->x[10] = sys_mount(dev_u, dir_u, fstype_u, flags, data_u);
            break;
        }
        case SYSCALL_UNLINKAT: {
            int64_t dirfd = (int64_t)cx->x[10];
            uint64_t path_u = cx->x[11];
            uint64_t flags  = cx->x[12];
            cx->x[10] = sys_unlinkat(dirfd, path_u, flags);
            break;
        }
        case SYSCALL_GETDENTS: {
            int fd = (int)cx->x[10];
            uint64_t dirp_u = cx->x[11];
            uint64_t len = cx->x[12];
            cx->x[10] = sys_getdents64(fd, dirp_u, len);
            break;
        }
        case SYSCALL_PIPE2: {
            uint64_t fds_u = cx->x[10];
            uint64_t flags = cx->x[11];
            cx->x[10] = sys_pipe2(fds_u, flags);
            break;
        }
        case SYSCALL_EXIT: {
            // k_puts("[kernel] sys_exit -> task_exit_current\n");
            task_exit_current(cx);          // 不会返回
            break;
        }
        case SYSCALL_YIELD: {
            task_yield_current();           // 调度后会切回来
            break;
        }
        case SYSCALL_GETTIME: {
            uint64_t ts_u = cx->x[10];
            uint64_t tz   = cx->x[11];
            cx->x[10] = sys_get_time(ts_u, tz);
            break;
        }
        case SYSCALL_GETPID: {
            cx->x[10] = sys_getpid();
            break;
        }
        case SYSCALL_GETPPID: {
            cx->x[10] = sys_getppid();
            break;
        }
        case SYSCALL_FSTAT: {
            int fd = (int)cx->x[10];
            uint64_t stat_u = cx->x[11];
            cx->x[10] = sys_fstat(fd, stat_u);
            break;
        }
        case SYSCALL_BRK: {
            uint64_t addr_u = cx->x[10];
            cx->x[10] = sys_brk(addr_u);
            break;
        }
        case SYSCALL_EXEC: {
            uint64_t path_u = cx->x[10];
            cx->x[10] = sys_exec(cx, path_u);
            break;
        }
        case SYSCALL_WAITPID: {
            int pid = (int)cx->x[10];
            uint64_t exit_code_u = cx->x[11];
            cx->x[10] = sys_waitpid(pid, exit_code_u);
            break;
        }
        case SYSCALL_UNAME: {
            uint64_t buf_u = cx->x[10];
            cx->x[10] = sys_uname(buf_u);
            break;
        }
        case SYSCALL_TIMES: {
            uint64_t tms_u = cx->x[10];
            cx->x[10] = sys_times(tms_u);
            break;
        }
        case SYSCALL_MMAP: {
            uint64_t addr   = cx->x[10];
            uint64_t len    = cx->x[11];
            uint64_t prot   = cx->x[12];
            uint64_t flags  = cx->x[13];
            uint64_t fd     = cx->x[14];
            uint64_t offset = cx->x[15];
            cx->x[10] = sys_mmap(addr, len, prot, flags, fd, offset);
            break;
        }
        case SYSCALL_MUNMAP: {
            uint64_t addr = cx->x[10];
            uint64_t len  = cx->x[11];
            cx->x[10] = sys_munmap(addr, len);
            break;
        }
        case SYSCALL_CLONE: {
            uint64_t flags = cx->x[10];
            uint64_t stack = cx->x[11];
            uint64_t ptid  = cx->x[12];
            uint64_t tls   = cx->x[13];
            uint64_t ctid  = cx->x[14];
            cx->x[10] = sys_clone(flags, stack, ptid, tls, ctid, cx);
            break;
        }
        default: {
            k_puts("Unknown syscall id: ");
            k_puthex(syscall_id);
            k_puts("\n");
            cx->x[10] = -1;
            break;
        }
        }
    } else {
        // 其他 trap，先简单打印然后死循环
        k_puts("TRAP scause=");
        k_puthex(scause);
        k_puts(" stval=");
        k_puthex(stval);
        k_puts(" sepc=");
        k_puthex(sepc);
        k_putc('\n');
        k_puts("else TRAP");
        while (1) {}

    }

    trap_return();
}
