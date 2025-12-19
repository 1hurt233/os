#pragma once
#include <stdint.h>
#include "trap.h"   // TrapContext

/*
 * HurtOS syscall 定义（内核侧）
 *
 * 用户态 ABI（RISC-V）：
 * - a7：syscall 号
 * - a0~a5：参数
 * - a0：返回值
 *
 * 说明：
 * - syscall 号沿用 Linux riscv64 的 syscall table，方便直接跑 musl/glibc/testsuit。
 * - 但本内核只实现了子集；部分 syscall 是 stub 或语义被简化，具体以实现为准。
 */

// ----------------------------
// Syscall numbers (Linux riscv64)
// ----------------------------
enum {
    SYSCALL_GETCWD    = 17,
    SYSCALL_DUP       = 23,
    SYSCALL_DUP3      = 24,
    SYSCALL_FCNTL     = 25,
    SYSCALL_IOCTL     = 29,
    SYSCALL_MKNODAT   = 33,
    SYSCALL_MKDIRAT   = 34,
    SYSCALL_UNLINKAT  = 35,
    SYSCALL_UMOUNT2   = 39,
    SYSCALL_MOUNT     = 40,
    SYSCALL_STATFS    = 43,
    SYSCALL_CHDIR     = 49,
    SYSCALL_FACCESSAT = 48,
    SYSCALL_FTRUNCATE = 46,
    SYSCALL_FCHMODAT  = 53,
    SYSCALL_FCHOWNAT  = 54,
    SYSCALL_OPENAT    = 56,
    SYSCALL_CLOSE     = 57,
    SYSCALL_PIPE2     = 59,
    SYSCALL_LSEEK     = 62,
    SYSCALL_GETDENTS  = 61,
    SYSCALL_READ      = 63,
    SYSCALL_WRITE     = 64,
    SYSCALL_WRITEV    = 66,
    SYSCALL_READLINKAT = 78,
    SYSCALL_NEWFSTATAT = 79,
    SYSCALL_FSTAT     = 80,
    SYSCALL_UTIMENSAT = 88,
    SYSCALL_PERSONALITY = 92,
    SYSCALL_EXIT      = 93,
    SYSCALL_EXIT_GROUP= 94,
    SYSCALL_SET_TID_ADDRESS = 96,
    SYSCALL_SET_ROBUST_LIST = 99,
    SYSCALL_GET_ROBUST_LIST = 100,
    SYSCALL_NANOSLEEP = 101,
    SYSCALL_CLOCK_GETTIME = 113,
    SYSCALL_SETITIMER = 103,
    SYSCALL_KILL      = 129,
    SYSCALL_SCHED_GETAFFINITY = 123,
    SYSCALL_YIELD     = 124,
    SYSCALL_RT_SIGACTION = 134,
    SYSCALL_RT_SIGPROCMASK = 135,
    SYSCALL_TIMES     = 153,
    SYSCALL_SETPGID   = 154,
    SYSCALL_UNAME     = 160,
    SYSCALL_GETRLIMIT = 163,
    SYSCALL_UMASK     = 166,
    SYSCALL_GETTIME   = 169,
    SYSCALL_GETPID    = 172,
    SYSCALL_GETPPID   = 173,
    SYSCALL_GETUID    = 174,
    SYSCALL_GETEUID   = 175,
    SYSCALL_GETGID    = 176,
    SYSCALL_GETEGID   = 177,
    SYSCALL_SETREGID  = 143,
    SYSCALL_SETGID    = 144,
    SYSCALL_SETREUID  = 145,
    SYSCALL_SETUID    = 146,
    SYSCALL_SETRESUID = 147,
    SYSCALL_SETRESGID = 149,
    SYSCALL_GETTID    = 178,
    SYSCALL_BRK       = 214,
    SYSCALL_MUNMAP    = 215,
    SYSCALL_CLONE     = 220,
    SYSCALL_EXEC      = 221,
    SYSCALL_MMAP      = 222,
    SYSCALL_MPROTECT  = 226,
    SYSCALL_MSYNC     = 227,
    SYSCALL_WAITPID   = 260,
    SYSCALL_PRLIMIT64 = 261,
};

// openat/mkdirat/unlinkat 的特殊 dirfd：表示“当前工作目录”（cwd）
#define AT_FDCWD (-100)

// 简化版时间结构：用于 gettimeofday/nanosleep
// - usec 表示微秒（0~999999）；与 Linux 的 timeval/timespec 并非完全等价
typedef struct {
    uint64_t sec;
    uint64_t usec;
} TimeVal;

// ----------------------------
// 文件/目录相关
// ----------------------------

// write(2)
// - a0=fd, a1=buf_u, a2=len
// - buf_u 为用户缓冲区（user VA）
// - 返回：写入字节数（>=0），失败返回 -1
uint64_t sys_write(uint64_t fd, uint64_t buf_u, uint64_t len);

// writev(2)
// - a0=fd, a1=iov_u, a2=iovcnt
// - 返回：写入字节数（>=0），失败返回 -errno
int64_t  sys_writev(uint64_t fd, uint64_t iov_u, int64_t iovcnt);

// read(2)
// - a0=fd, a1=buf_u, a2=len
// - buf_u 为用户缓冲区（user VA）
// - 返回：读取字节数（>=0），失败返回 -1
int64_t  sys_read(uint64_t fd, uint64_t buf_u, uint64_t len);

// ioctl(2)（最小实现：多数命令返回 -ENOTTY）
int64_t  sys_ioctl(int fd, uint64_t req, uint64_t arg);

// fcntl(2)（最小实现：支持常用 FD flags）
int64_t  sys_fcntl(int fd, int cmd, uint64_t arg);

// faccessat(2)
int64_t  sys_faccessat(int64_t dirfd, uint64_t path_u, uint64_t mode);

// statfs(2)
int64_t  sys_statfs(uint64_t path_u, uint64_t buf_u);

// fchmodat(2) / fchownat(2)（最小实现：忽略权限模型）
int64_t  sys_fchmodat(int64_t dirfd, uint64_t path_u, uint64_t mode, uint64_t flags);
int64_t  sys_fchownat(int64_t dirfd, uint64_t path_u, int64_t owner, int64_t group, uint64_t flags);

// ftruncate(2)
int64_t  sys_ftruncate(int fd, uint64_t length);

// openat(2)
// - a0=dirfd, a1=path_u, a2=flags, a3=mode
// - path_u 为用户字符串指针（user VA）
// - 支持 AT_FDCWD 与“目录 fd”两种相对路径解析；mode 当前忽略；flags 只支持子集
// - 返回：fd（>=0），失败返回 -1
int64_t  sys_openat(int64_t dirfd, uint64_t path_u, uint64_t flags, uint64_t mode);

// close(2)
// - a0=fd
// - 返回：0 成功，-1 失败
int64_t  sys_close(uint64_t fd);

// pipe2(2)
// - a0=fds_u, a1=flags
// - fds_u 指向用户空间 int[2]；当前实现忽略 flags
// - 返回：0 成功，-1 失败
int64_t  sys_pipe2(uint64_t fds_u, uint64_t flags);

// getdents64(2)
// - a0=fd, a1=dirp_u, a2=len
// - dirp_u 为用户缓冲区（user VA），写回 linux_dirent64 序列
// - 返回：写入字节数（>=0），失败返回 -1
int64_t  sys_getdents64(int fd, uint64_t dirp_u, uint64_t len);

// fstat(2)
// - a0=fd, a1=stat_u（用户指针）
// - 写回一个简化版 KStat（非完整 Linux struct stat）
// - 返回：0 成功，-1 失败
int64_t  sys_fstat(int fd, uint64_t stat_u);

// newfstatat(2)
int64_t  sys_newfstatat(int64_t dirfd, uint64_t path_u, uint64_t stat_u, uint64_t flags);

// readlinkat(2)
int64_t  sys_readlinkat(int64_t dirfd, uint64_t path_u, uint64_t buf_u, uint64_t bufsiz);

// utimensat(2)
int64_t  sys_utimensat(int64_t dirfd, uint64_t path_u, uint64_t times_u, uint64_t flags);

// getcwd(2)
// - a0=buf_u, a1=size
// - buf_u 为用户缓冲区（user VA），写回 '\0' 结尾 cwd 字符串
// - 返回：成功返回 buf_u（与 Linux 一致），失败返回 0
uint64_t sys_getcwd(uint64_t buf_u, uint64_t size);

// chdir(2)
// - a0=path_u（用户字符串指针）
// - 更新当前进程 cwd（影响 openat/mkdirat/unlinkat 的相对路径解析）
// - 返回：0 成功，-1 失败
int64_t  sys_chdir(uint64_t path_u);

// mkdirat(2)
// - a0=dirfd, a1=path_u, a2=mode
// - 支持 AT_FDCWD 与“目录 fd”两种相对路径解析；mode 当前忽略
// - 返回：0 成功，-1 失败
int64_t  sys_mkdirat(int64_t dirfd, uint64_t path_u, uint64_t mode);

// mknodat(2)（mkfifo/mknod 依赖）
int64_t  sys_mknodat(int64_t dirfd, uint64_t path_u, uint64_t mode, uint64_t dev);

// unlinkat(2)
// - a0=dirfd, a1=path_u, a2=flags
// - 支持 AT_FDCWD 与“目录 fd”两种相对路径解析；当前实现忽略 flags
// - 返回：0 成功，-1 失败
int64_t  sys_unlinkat(int64_t dirfd, uint64_t path_u, uint64_t flags);

// uname(2)
// - a0=buf_u（用户指针），写回 utsname（内核内定义的简化结构体布局）
// - 返回：0 成功，-1 失败
int64_t  sys_uname(uint64_t buf_u);

// getrlimit(2) / prlimit64(2)（最小实现：主要用于支持 getdtablesize()）
int64_t  sys_getrlimit(int resource, uint64_t rlim_u);
int64_t  sys_prlimit64(int64_t pid, int resource, uint64_t new_limit_u, uint64_t old_limit_u);

// dup(2)
// - a0=oldfd
// - 返回：新 fd（>=0），失败返回 -1
int64_t  sys_dup(int oldfd);

// dup3(2)
// - a0=oldfd, a1=newfd, a2=flags
// - 当前实现忽略 flags；oldfd==newfd 时直接返回 newfd
// - 返回：newfd（>=0），失败返回 -1
int64_t  sys_dup3(int oldfd, int newfd, int flags);

// mount(2)
// - 当前为最小 stub：直接返回 0（成功），仅用于兼容部分测例
int64_t  sys_mount(uint64_t dev_u, uint64_t dir_u, uint64_t fstype_u,
                   uint64_t flags, uint64_t data_u);

// umount2(2)
// - 当前为最小 stub：直接返回 0（成功），仅用于兼容部分测例
int64_t  sys_umount2(uint64_t dir_u, uint64_t flags);

// set_robust_list(2) / get_robust_list(2)（最小实现：仅用于兼容 libc 启动代码）
int64_t sys_set_robust_list(uint64_t head_u, uint64_t len);
int64_t sys_get_robust_list(int pid, uint64_t head_ptr_u, uint64_t len_ptr_u);

// ----------------------------
// 进程/内存相关
// ----------------------------

// getpid(2) / getppid(2)
// - 返回：当前进程 pid / 父进程 pid（initproc 的 ppid 返回 0）
int64_t  sys_getpid(void);
int64_t  sys_getppid(void);
int64_t  sys_getuid(void);
int64_t  sys_geteuid(void);
int64_t  sys_getgid(void);
int64_t  sys_getegid(void);
int64_t  sys_setuid(int64_t uid);
int64_t  sys_setreuid(int64_t ruid, int64_t euid);
int64_t  sys_setregid(int64_t rgid, int64_t egid);
int64_t  sys_setgid(int64_t gid);
int64_t  sys_gettid(void);
int64_t  sys_setresuid(int64_t ruid, int64_t euid, int64_t suid);
int64_t  sys_setresgid(int64_t rgid, int64_t egid, int64_t sgid);
int64_t  sys_umask(int64_t mask);
int64_t  sys_personality(uint64_t persona);

// clone(2)（musl 的 fork 也常用该号）
// - a0=flags, a1=stack, a2=ptid, a3=tls, a4=ctid
// - 当前实现更接近 fork：完整拷贝用户页表；flags/ptid/tls/ctid 暂时忽略；
//   stack!=0 时覆盖子任务用户态 sp；返回遵循 fork：父返回子 pid，子返回 0
int64_t  sys_clone(uint64_t flags, uint64_t stack, uint64_t ptid,
                   uint64_t tls, uint64_t ctid, TrapContext *cx);

// execve(2)（当前实现等价 exec(path)）
// - a0=path_u（用户字符串指针），argv/envp 当前忽略
// - 成功：加载 ELF 并直接跳转到新程序入口（不返回）
// - 失败：返回 -1
int64_t  sys_exec(TrapContext *cx, uint64_t path_u);

// waitpid/wait4(2)
// - a0=pid, a1=exit_code_u, a2=options
// - 当前实现为阻塞等待：没有已退出子进程会 yield 再重试，直到有子进程退出或无子进程
// - exit_code_u 为用户指针，写回的 status 遵循 Linux wait 状态编码的最小子集：
//   正常退出：status = (exit_code & 0xff) << 8
// - 返回：成功返回 child_pid，失败返回 -1
int64_t  sys_waitpid(int pid, uint64_t exit_code_u, int options);

// brk(2)
// - a0=addr_u；addr_u==0 表示查询当前 brk
// - 扩容会按页补映射；缩容仅更新 brk，不回收页
// - 返回：新的 brk 值（或当前 brk）
uint64_t sys_brk(uint64_t addr_u);

// mmap(2)
// - a0=addr, a1=len, a2=prot, a3=flags, a4=fd, a5=offset
// - 当前实现为简化版：默认从 t->mmap_base 起向上连续分配；支持匿名映射与“预读”文件映射的子集
// - 返回：成功返回映射起始 VA，失败返回 (uint64_t)-1
uint64_t sys_mmap(uint64_t addr, uint64_t len, uint64_t prot,
                  uint64_t flags, uint64_t fd, uint64_t offset);

// munmap(2)
// - a0=addr, a1=len；按页取消映射并回收物理页
// - 返回：0 成功，-1 失败
int64_t  sys_munmap(uint64_t addr, uint64_t len);

// fork(2)（预留接口）
// - 当前 trap 分发走的是 sys_clone；该函数存在但未作为 syscall 入口使用
int64_t  sys_fork(TrapContext *cx);

// ----------------------------
// 时间相关
// ----------------------------

// gettimeofday(2)
// - a0=ts_u, a1=tz；tz 忽略；ts_u 写回 TimeVal(sec,usec)
// - 返回：0 成功，-1 失败
int64_t  sys_get_time(uint64_t ts_u, uint64_t tz);

// nanosleep(2)
// - a0=req_u, a1=rem_u；当前实现使用 TimeVal(sec,usec) 而非 Linux timespec
// - 返回：0 成功，-1 失败
int64_t  sys_nanosleep(uint64_t req_u, uint64_t rem_u);

// clock_gettime(2)
int64_t  sys_clock_gettime(uint64_t clk_id, uint64_t tp_u);

// setitimer(2)
int64_t  sys_setitimer(uint64_t which, uint64_t new_value_u, uint64_t old_value_u);

// lseek(2)
int64_t  sys_lseek(int fd, int64_t offset, int whence);

// rt_sigaction/rt_sigprocmask (signals)
int64_t  sys_rt_sigaction(int signum, uint64_t act_u, uint64_t oldact_u, uint64_t sigsetsize);
int64_t  sys_rt_sigprocmask(int how, uint64_t set_u, uint64_t oldset_u, uint64_t sigsetsize);

// msync(2)
int64_t  sys_msync(uint64_t addr, uint64_t len, uint64_t flags);

// setpgid(2)
int64_t  sys_setpgid(int pid, int pgid);

// kill(2)
int64_t  sys_kill(int pid, int sig);

// set_tid_address(2)
int64_t  sys_set_tid_address(uint64_t tidptr_u);

// sched_getaffinity(2)
int64_t  sys_sched_getaffinity(int pid, uint64_t cpusetsize, uint64_t mask_u);

// mprotect(2)
int64_t  sys_mprotect(uint64_t addr, uint64_t len, uint64_t prot);

// times(2)
// - a0=tms_u；当前实现写回 0 并返回 0（stub）
int64_t  sys_times(uint64_t tms_u);
