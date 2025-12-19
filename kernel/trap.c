// kernel/trap.c
#include "trap.h"
#include "csr.h"
#include "sbi.h"
#include "app.h"
#include "task.h"
#include "timer.h"
#include "syscall.h"
#include "fs.h"
#include "kerrno.h"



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
        case SYSCALL_FCNTL: {
            int fd = (int)cx->x[10];
            int cmd = (int)cx->x[11];
            uint64_t arg = cx->x[12];
            cx->x[10] = sys_fcntl(fd, cmd, arg);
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
        case SYSCALL_FACCESSAT: {
            int64_t dirfd = (int64_t)cx->x[10];
            uint64_t path_u = cx->x[11];
            uint64_t mode = cx->x[12];
            cx->x[10] = sys_faccessat(dirfd, path_u, mode);
            break;
        }
        case SYSCALL_FCHMODAT: {
            int64_t dirfd = (int64_t)cx->x[10];
            uint64_t path_u = cx->x[11];
            uint64_t mode = cx->x[12];
            uint64_t flags = cx->x[13];
            cx->x[10] = sys_fchmodat(dirfd, path_u, mode, flags);
            break;
        }
        case SYSCALL_FCHOWNAT: {
            int64_t dirfd = (int64_t)cx->x[10];
            uint64_t path_u = cx->x[11];
            int64_t owner = (int64_t)cx->x[12];
            int64_t group = (int64_t)cx->x[13];
            uint64_t flags = cx->x[14];
            cx->x[10] = sys_fchownat(dirfd, path_u, owner, group, flags);
            break;
        }
        case SYSCALL_MKNODAT: {
            int64_t dirfd = (int64_t)cx->x[10];
            uint64_t path_u = cx->x[11];
            uint64_t mode = cx->x[12];
            uint64_t dev = cx->x[13];
            cx->x[10] = sys_mknodat(dirfd, path_u, mode, dev);
            break;
        }
        case SYSCALL_MKDIRAT: {
            int64_t  dirfd  = (int64_t)cx->x[10];
            uint64_t path_u = cx->x[11];
            uint64_t mode   = cx->x[12];
            cx->x[10] = sys_mkdirat(dirfd, path_u, mode);
            break;
        }
        case SYSCALL_FTRUNCATE: {
            int fd = (int)cx->x[10];
            uint64_t length = cx->x[11];
            cx->x[10] = sys_ftruncate(fd, length);
            break;
        }
        case SYSCALL_WRITE: {
            uint64_t fd  = cx->x[10];
            uint64_t buf = cx->x[11];
            uint64_t len = cx->x[12];
            cx->x[10] = sys_write(fd, buf, len);
            break;
        }
        case SYSCALL_WRITEV: {
            uint64_t fd = cx->x[10];
            uint64_t iov_u = cx->x[11];
            int64_t iovcnt = (int64_t)cx->x[12];
            cx->x[10] = sys_writev(fd, iov_u, iovcnt);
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
        case SYSCALL_IOCTL: {
            int fd = (int)cx->x[10];
            uint64_t req = cx->x[11];
            uint64_t arg = cx->x[12];
            cx->x[10] = sys_ioctl(fd, req, arg);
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
        case SYSCALL_LSEEK: {
            int fd = (int)cx->x[10];
            int64_t offset = (int64_t)cx->x[11];
            int whence = (int)cx->x[12];
            cx->x[10] = sys_lseek(fd, offset, whence);
            break;
        }
        case SYSCALL_NANOSLEEP: {
            uint64_t req_u = cx->x[10];
            uint64_t rem_u = cx->x[11];
            cx->x[10] = sys_nanosleep(req_u, rem_u);
            break;
        }
        case SYSCALL_SETITIMER: {
            uint64_t which = cx->x[10];
            uint64_t new_u = cx->x[11];
            uint64_t old_u = cx->x[12];
            cx->x[10] = sys_setitimer(which, new_u, old_u);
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
        case SYSCALL_STATFS: {
            uint64_t path_u = cx->x[10];
            uint64_t buf_u = cx->x[11];
            cx->x[10] = sys_statfs(path_u, buf_u);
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
        case SYSCALL_EXIT_GROUP: {
            task_exit_current(cx);          // 简化：等价于 exit()
            break;
        }
        case SYSCALL_SET_TID_ADDRESS: {
            uint64_t tidptr_u = cx->x[10];
            cx->x[10] = sys_set_tid_address(tidptr_u);
            break;
        }
        case SYSCALL_SET_ROBUST_LIST: {
            uint64_t head_u = cx->x[10];
            uint64_t len = cx->x[11];
            cx->x[10] = sys_set_robust_list(head_u, len);
            break;
        }
        case SYSCALL_GET_ROBUST_LIST: {
            int pid = (int)cx->x[10];
            uint64_t head_ptr_u = cx->x[11];
            uint64_t len_ptr_u = cx->x[12];
            cx->x[10] = sys_get_robust_list(pid, head_ptr_u, len_ptr_u);
            break;
        }
        case SYSCALL_SCHED_GETAFFINITY: {
            int pid = (int)cx->x[10];
            uint64_t cpusetsize = cx->x[11];
            uint64_t mask_u = cx->x[12];
            cx->x[10] = sys_sched_getaffinity(pid, cpusetsize, mask_u);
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
        case SYSCALL_CLOCK_GETTIME: {
            uint64_t clk_id = cx->x[10];
            uint64_t tp_u = cx->x[11];
            cx->x[10] = sys_clock_gettime(clk_id, tp_u);
            break;
        }
        case SYSCALL_RT_SIGACTION: {
            int signum = (int)cx->x[10];
            uint64_t act_u = cx->x[11];
            uint64_t oldact_u = cx->x[12];
            uint64_t sigsetsize = cx->x[13];
            cx->x[10] = sys_rt_sigaction(signum, act_u, oldact_u, sigsetsize);
            break;
        }
        case SYSCALL_RT_SIGPROCMASK: {
            int how = (int)cx->x[10];
            uint64_t set_u = cx->x[11];
            uint64_t oldset_u = cx->x[12];
            uint64_t sigsetsize = cx->x[13];
            cx->x[10] = sys_rt_sigprocmask(how, set_u, oldset_u, sigsetsize);
            break;
        }
        case SYSCALL_KILL: {
            int pid = (int)cx->x[10];
            int sig = (int)cx->x[11];
            cx->x[10] = sys_kill(pid, sig);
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
        case SYSCALL_GETUID: {
            cx->x[10] = sys_getuid();
            break;
        }
        case SYSCALL_GETEUID: {
            cx->x[10] = sys_geteuid();
            break;
        }
        case SYSCALL_GETGID: {
            cx->x[10] = sys_getgid();
            break;
        }
        case SYSCALL_GETEGID: {
            cx->x[10] = sys_getegid();
            break;
        }
        case SYSCALL_SETUID: {
            int64_t uid = (int64_t)cx->x[10];
            cx->x[10] = sys_setuid(uid);
            break;
        }
        case SYSCALL_SETREUID: {
            int64_t ruid = (int64_t)cx->x[10];
            int64_t euid = (int64_t)cx->x[11];
            cx->x[10] = sys_setreuid(ruid, euid);
            break;
        }
        case SYSCALL_SETREGID: {
            int64_t rgid = (int64_t)cx->x[10];
            int64_t egid = (int64_t)cx->x[11];
            cx->x[10] = sys_setregid(rgid, egid);
            break;
        }
        case SYSCALL_SETGID: {
            int64_t gid = (int64_t)cx->x[10];
            cx->x[10] = sys_setgid(gid);
            break;
        }
        case SYSCALL_SETRESUID: {
            int64_t ruid = (int64_t)cx->x[10];
            int64_t euid = (int64_t)cx->x[11];
            int64_t suid = (int64_t)cx->x[12];
            cx->x[10] = sys_setresuid(ruid, euid, suid);
            break;
        }
        case SYSCALL_SETRESGID: {
            int64_t rgid = (int64_t)cx->x[10];
            int64_t egid = (int64_t)cx->x[11];
            int64_t sgid = (int64_t)cx->x[12];
            cx->x[10] = sys_setresgid(rgid, egid, sgid);
            break;
        }
        case SYSCALL_GETTID: {
            cx->x[10] = sys_gettid();
            break;
        }
        case SYSCALL_FSTAT: {
            int fd = (int)cx->x[10];
            uint64_t stat_u = cx->x[11];
            cx->x[10] = sys_fstat(fd, stat_u);
            break;
        }
        case SYSCALL_NEWFSTATAT: {
            int64_t dirfd = (int64_t)cx->x[10];
            uint64_t path_u = cx->x[11];
            uint64_t stat_u = cx->x[12];
            uint64_t flags = cx->x[13];
            cx->x[10] = sys_newfstatat(dirfd, path_u, stat_u, flags);
            break;
        }
        case SYSCALL_READLINKAT: {
            int64_t dirfd = (int64_t)cx->x[10];
            uint64_t path_u = cx->x[11];
            uint64_t buf_u = cx->x[12];
            uint64_t bufsiz = cx->x[13];
            cx->x[10] = sys_readlinkat(dirfd, path_u, buf_u, bufsiz);
            break;
        }
        case SYSCALL_UTIMENSAT: {
            int64_t dirfd = (int64_t)cx->x[10];
            uint64_t path_u = cx->x[11];
            uint64_t times_u = cx->x[12];
            uint64_t flags = cx->x[13];
            cx->x[10] = sys_utimensat(dirfd, path_u, times_u, flags);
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
            int options = (int)cx->x[12];
            cx->x[10] = sys_waitpid(pid, exit_code_u, options);
            break;
        }
        case SYSCALL_PRLIMIT64: {
            int64_t pid = (int64_t)cx->x[10];
            int resource = (int)cx->x[11];
            uint64_t new_limit_u = cx->x[12];
            uint64_t old_limit_u = cx->x[13];
            cx->x[10] = sys_prlimit64(pid, resource, new_limit_u, old_limit_u);
            break;
        }
        case SYSCALL_UNAME: {
            uint64_t buf_u = cx->x[10];
            cx->x[10] = sys_uname(buf_u);
            break;
        }
        case SYSCALL_GETRLIMIT: {
            int resource = (int)cx->x[10];
            uint64_t rlim_u = cx->x[11];
            cx->x[10] = sys_getrlimit(resource, rlim_u);
            break;
        }
        case SYSCALL_UMASK: {
            int64_t mask = (int64_t)cx->x[10];
            cx->x[10] = sys_umask(mask);
            break;
        }
        case SYSCALL_TIMES: {
            uint64_t tms_u = cx->x[10];
            cx->x[10] = sys_times(tms_u);
            break;
        }
        case SYSCALL_PERSONALITY: {
            uint64_t persona = cx->x[10];
            cx->x[10] = sys_personality(persona);
            break;
        }
        case SYSCALL_SETPGID: {
            int pid = (int)cx->x[10];
            int pgid = (int)cx->x[11];
            cx->x[10] = sys_setpgid(pid, pgid);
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
        case SYSCALL_MPROTECT: {
            uint64_t addr = cx->x[10];
            uint64_t len  = cx->x[11];
            uint64_t prot = cx->x[12];
            cx->x[10] = sys_mprotect(addr, len, prot);
            break;
        }
        case SYSCALL_MSYNC: {
            uint64_t addr = cx->x[10];
            uint64_t len  = cx->x[11];
            uint64_t flags = cx->x[12];
            cx->x[10] = sys_msync(addr, len, flags);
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
            cx->x[10] = -ENOSYS;
            break;
        }
        }
    } else {
        // 其他 trap：如果来自用户态，按“信号终止”最小语义杀死进程，避免整个内核卡死
        const uint64_t SSTATUS_SPP = 1ULL << 8;
        int from_user = (cx && ((cx->sstatus & SSTATUS_SPP) == 0));
        if (from_user) {
            int sig = 11; // SIGSEGV
            if (!is_interrupt && cause_code == 2) {
                sig = 4; // SIGILL
            }
            task_kill_current(sig);
            while (1) {}
        }

        // 内核态异常：打印后死循环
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
