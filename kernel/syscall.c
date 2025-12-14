#include "syscall.h"
#include <stddef.h>
#include "sbi.h"
#include "task.h"
#include "timer.h"
#include "app.h"
#include "csr.h"
#include "fs.h"
#include "string.h"

static int copy_from_user(PageTable *upt,
                          void *k_dst,
                          uintptr_t u_src,
                          size_t len)
{
    uint8_t *kd = (uint8_t *)k_dst;
    size_t remain = len;

    while (remain > 0) {
        uintptr_t page_off = u_src & (PAGE_SIZE - 1);
        size_t chunk = PAGE_SIZE - page_off;
        if (chunk > remain) chunk = remain;

        uintptr_t kva = user_va_to_kva(upt, u_src);
        if (kva == 0) {
            return -1;  // 用户地址无效/不可读
        }

        uint8_t *src = (uint8_t *)kva;
        for (size_t i = 0; i < chunk; i++) {
            kd[i] = src[i];
        }

        kd     += chunk;
        u_src  += chunk;
        remain -= chunk;
    }
    return 0;
}
static int copy_to_user(PageTable *upt,
                        uintptr_t u_dst,
                        const void *k_src,
                        size_t len)
{
    const uint8_t *ks = (const uint8_t *)k_src;
    size_t remain = len;

    while (remain > 0) {
        uintptr_t page_off = u_dst & (PAGE_SIZE - 1);
        size_t chunk = PAGE_SIZE - page_off;
        if (chunk > remain) chunk = remain;

        uintptr_t kva = user_va_to_kva(upt, u_dst);
        if (kva == 0) {
            return -1;  // 用户地址无效/不可写
        }

        uint8_t *dst = (uint8_t *)kva;
        for (size_t i = 0; i < chunk; i++) {
            dst[i] = ks[i];
        }

        ks     += chunk;
        u_dst  += chunk;
        remain -= chunk;
    }
    return 0;
}


uint64_t sys_write(uint64_t fd, uint64_t buf, uint64_t len)
{
    Task *t = task_current();
    PageTable *upt = current_user_pagetable();
    if (!upt) return -1;

    File *f = task_get_file(t, (int)fd);
    if (!f || !f->writable || !f->write) {
        return -1;
    }

    long ret = f->write(f, upt, buf, (size_t)len);
    return (uint64_t)ret;
}

int64_t sys_read(uint64_t fd, uint64_t buf, uint64_t len)
{
    Task *t = task_current();
    PageTable *upt = current_user_pagetable();
    if (!upt) return -1;

    File *f = task_get_file(t, (int)fd);
    if (!f || !f->readable || !f->read) {
        return -1;
    }

    long ret = f->read(f, upt, buf, (size_t)len);
    return (int64_t)ret;
}

int64_t sys_get_time(uint64_t ts_u, uint64_t tz)
{
    (void)tz;

    PageTable *upt = current_user_pagetable();
    if (!upt) {
        return -1;
    }

    uint64_t usec_total = get_time_us();
    TimeVal tv;
    tv.sec  = usec_total / 1000000ull;
    tv.usec = usec_total % 1000000ull;

    if (copy_to_user(upt, ts_u, &tv, sizeof(TimeVal)) < 0) {
        return -1;
    }
    return 0;
}

int64_t sys_getpid(void) {
    Task *t = task_current();
    return (int64_t)t->pid;
}


extern void trap_handler(void);
extern void trap_return(void);

int64_t sys_fork(TrapContext *parent_cx)
{
    Task *parent = task_current();
    Task *child  = task_alloc_slot();
    if (!child) {
        return -1;
    }

    // 基本字段
    child->pid        = alloc_pid();
    child->parent_pid = parent->pid;
    child->exit_code  = 0;
    child->status     = TASK_READY;

    // 分配一个新的内核栈
    size_t child_idx = (size_t)(child - TASK_MANAGER.tasks);
    uintptr_t kstack_top = get_kstack_top(child_idx);
    child->kstack_top = kstack_top;

    // 克隆用户页表
    user_pagetable_clone(&child->user_pt, &child->trap_cx, &child->user_satp,
                         &parent->user_pt, parent->trap_cx);

    // 初始化子进程的 TrapContext：复制父的，然后修补
    *child->trap_cx = *parent_cx;
    child->trap_cx->x[10] = 0;                 // 子进程 fork 返回 0
    child->trap_cx->kernel_sp = kstack_top;    // 用自己的内核栈
    // kernel_satp / trap_handler 可以直接从父进程复制

    task_dup_fd_table(child, parent);//复制文件表

    // 初始化 S 态上下文
    task_cx_init(&child->task_cx, kstack_top);

    // 父进程看到的是子 pid
    return (int64_t)child->pid;
}

int64_t sys_exec(TrapContext *old_cx, uint64_t path_u)
{
    Task *t = task_current();
    PageTable *upt = current_user_pagetable();
    if (!upt) return -1;

    // 路径缓冲区：支持 exec("/xxx/hello")，同时也给相对路径留空间
    char name[128];
    if (copy_from_user(upt, name, path_u, sizeof(name) - 1) < 0) {
        return -1;
    }
    name[sizeof(name) - 1] = '\0';

    // 确认用户字符串在缓冲区内有 '\0'
    int ok = 0;
    for (int i = 0; i < (int)sizeof(name); i++) {
        if (name[i] == '\0') { ok = 1; break; }
    }
    if (!ok) return -1;

    // ----------------------------
    // Trim whitespace / CRLF
    // ----------------------------
    // QEMU/SBI console input often ends with '\r' (CR) and/or '\n' (LF).
    // If the user shell forwards the raw token to exec, the path may become
    // "hello\r" or "/musl/hello\r". This is *not* visible in plain prints,
    // but ext4 lookup will fail with ENOENT.
    //
    // We defensively trim both leading and trailing whitespaces here.

    // 1) Drop leading spaces/tabs.
    size_t lead = 0;
    while (name[lead] == ' ' || name[lead] == '\t' || name[lead] == '\r' || name[lead] == '\n') {
        lead++;
    }
    if (lead > 0) {
        size_t j = 0;
        while (name[lead + j] != '\0') {
            name[j] = name[lead + j];
            j++;
        }
        name[j] = '\0';
    }

    // 2) Drop trailing spaces/tabs/CR/LF.
    size_t nlen = strlen(name);
    while (nlen > 0) {
        char c = name[nlen - 1];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            name[nlen - 1] = '\0';
            nlen--;
        } else {
            break;
        }
    }

    // Treat empty as invalid.
    if (name[0] == '\0') {
        return -1;
    }

    // 1) Route-B：绝对路径直接走 ext4 按段装载
    if (name[0] == '/') {
        if (load_elf_for_task_from_ext4(t, name, old_cx) == 0) {
            trap_return();
            return 0;
        }
        // 用户显式给了绝对路径，就不要再去“猜”内置 app 名字了
        return -1;
    }

    // 2) 相对路径：
    //    - 如果 name 里已经包含 '/'，我们尝试把它当作相对根目录："musl/hello" -> "/musl/hello"
    //    - 否则按常用目录搜索：/musl/<name>, /glibc/<name>
    char pathbuf[160];
    int has_slash = 0;
    for (const char *p = name; *p; p++) {
        if (*p == '/') { has_slash = 1; break; }
    }

    if (has_slash) {
        size_t nlen = strlen(name);
        if (1 + nlen < sizeof(pathbuf)) {
            pathbuf[0] = '/';
            strcpy(&pathbuf[1], name);
            if (load_elf_for_task_from_ext4(t, pathbuf, old_cx) == 0) {
                trap_return();
                return 0;
            }
        }
    } else {
        const char *prefixes[] = { "/musl/", "/glibc/" };
        for (int i = 0; i < 2; i++) {
            const char *pre = prefixes[i];
            size_t plen = strlen(pre);
            size_t nlen = strlen(name);
            if (plen + nlen < sizeof(pathbuf)) {
                strcpy(pathbuf, pre);
                strcpy(pathbuf + plen, name);
                if (load_elf_for_task_from_ext4(t, pathbuf, old_cx) == 0) {
                    trap_return();
                    return 0;
                }
            }
        }
    }

    // 3) 回退到内置应用加载（按名字或数字）
    int app_id = app_find_by_name(name);
    if (app_id < 0) {
        // Try parsing as number
        int val = 0;
        char *p = name;
        while (*p >= '0' && *p <= '9') {
            val = val * 10 + (*p - '0');
            p++;
        }
        if (*p == '\0') app_id = val;
    }
    
    if (app_id < 0 || app_id >= MAX_APP_NUM) {
         return -1;
    }

    const uint8_t *app_data = app_get_data(app_id);
    size_t app_size = app_get_size(app_id);
    if (app_data && app_size > 0) {
        if (load_elf_for_task(t, app_data, app_size, old_cx) == 0) {
            trap_return();
            return 0;
        }
    }
    return -1;
}

int64_t sys_waitpid(int pid, uint64_t exit_code_u)
{
    Task *parent = task_current();
    int   found_child = 0;

    // 遍历所有任务，找 parent_pid == parent->pid 的
    for (size_t i = 0; i < TASK_MANAGER.num_app; i++) {
        Task *t = &TASK_MANAGER.tasks[i];
        if (t->status == TASK_UNINIT) continue;
        if (t->parent_pid != parent->pid) continue;

        // 到这里说明是子进程
        if (pid != -1 && t->pid != pid) {
            continue;
        }
        found_child = 1;

        if (t->status == TASK_EXITED) {
            // 子进程已经退出了，可以“收尸”
            if (exit_code_u != 0) {
                PageTable *upt = current_user_pagetable();
                if (upt && copy_to_user(upt, exit_code_u,
                                        &t->exit_code,
                                        sizeof(int32_t)) < 0) {
                    // 拷贝失败就直接视作错误
                    return -1;
                }
            }
            int child_pid = t->pid;
            // 释放这个 slot，供以后 fork 复用
            t->status = TASK_UNINIT;
            return child_pid;
        }
    }

    if (!found_child) {
        return -1;    // 根本没有这样的子进程
    }
    return -2;        // 有子进程，但都没退出
}

int64_t sys_open(uint64_t path_u, uint64_t flags, uint64_t mode)
{
    (void)mode;  // 目前用不到文件权限

    Task *t = task_current();
    PageTable *upt = current_user_pagetable();
    if (!upt) return -1;

    char name[64];
    if (copy_from_user(upt, name, path_u, sizeof(name) - 1) < 0) {
        return -1;
    }
    name[sizeof(name) - 1] = '\0';

    // 确保字符串里有 '\0'
    int ok = 0;
    for (int i = 0; i < (int)sizeof(name); i++) {
        if (name[i] == '\0') { ok = 1; break; }
    }
    if (!ok) return -1;

    File *f = fs_open_file(name, (int)flags);
    if (!f) {
        return -1;
    }

    int fd = task_alloc_fd(t, f);
    if (fd < 0) {
        // 这个进程 fd 表满了，释放刚刚打开的文件
        fs_file_close(f);
        return -1;
    }
    return (int64_t)fd;
}

int64_t sys_close(uint64_t fd)
{
    return sys_close_fd((int)fd);
}


