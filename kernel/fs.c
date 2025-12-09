// kernel/fs.c
#include "fs.h"
#include "task.h"
#include "sbi.h"

// 这里假设 syscall.c 里已经有 copy_to_user / copy_from_user
extern int copy_to_user(PageTable *pt, uintptr_t u_dst,
                        const void *k_src, size_t len);
extern int copy_from_user(PageTable *pt, void *k_dst,
                          uintptr_t u_src, size_t len);

// ==== 标准输入：从 SBI 控制台读一个字符 ====

static long stdin_read(File *f, PageTable *upt,
                       uintptr_t u_buf, size_t len)
{
    (void)f;
    if (len == 0) return 0;

    int ch;
    // 简单起见：忙等直到有一个字符（你本来 sys_read 就是这么做的）
    do {
        ch = sbi_console_getchar();
    } while (ch == -1);

    uint8_t c = (uint8_t)ch;
    if (copy_to_user(upt, u_buf, &c, 1) < 0) {
        return -1;
    }
    return 1;   // 读了 1 字节
}

static long stdin_write(File *f, PageTable *upt,
                        uintptr_t u_buf, size_t len)
{
    (void)f; (void)upt; (void)u_buf; (void)len;
    // 往 stdin 写没有意义，直接报错
    return -1;
}

File *file_new_stdin(void)
{
    // 懒得做动态分配，先用一个全局静态对象充当 stdin
    static File stdin_file = {
        .type     = FD_STDIN,
        .readable = 1,
        .writable = 0,
        .ref_cnt  = 1,
        .read     = stdin_read,
        .write    = stdin_write,
        .inner    = NULL,
    };
    return &stdin_file;
}

// ==== 标准输出：从用户空间拷一段数据出来，用 putchar 打印 ====

static long stdout_read(File *f, PageTable *upt,
                        uintptr_t u_buf, size_t len)
{
    (void)f; (void)upt; (void)u_buf; (void)len;
    return -1;
}

static long stdout_write(File *f, PageTable *upt,
                         uintptr_t u_buf, size_t len)
{
    (void)f;
    if (len == 0) return 0;

    uint8_t buf[256];   // 分段拷贝，避免栈爆
    size_t written = 0;

    while (written < len) {
        size_t chunk = len - written;
        if (chunk > sizeof(buf)) chunk = sizeof(buf);

        if (copy_from_user(upt, buf, u_buf + written, chunk) < 0) {
            return -1;
        }

        for (size_t i = 0; i < chunk; i++) {
            sbi_console_putchar(buf[i]);
        }
        written += chunk;
    }
    return (long)written;
}

File *file_new_stdout(void)
{
    static File stdout_file = {
        .type     = FD_STDOUT,
        .readable = 0,
        .writable = 1,
        .ref_cnt  = 1,
        .read     = stdout_read,
        .write    = stdout_write,
        .inner    = NULL,
    };
    return &stdout_file;
}


// ==== Task 里的 fd_table 管理 ====

// 将文件挂载到进程的fd_table
int task_alloc_fd(Task *t, File *f)
{
    for (int i = 0; i < MAX_FD; i++) {
        if (t->fd_table[i] == NULL) {
            t->fd_table[i] = f;
            f->ref_cnt++;
            return i;
        }
    }
    return -1;
}


//根据fd号返回某进程的文件 
File *task_get_file(Task *t, int fd)
{
    if (fd < 0 || fd >= MAX_FD) return NULL;
    return t->fd_table[fd];
}


//将父进程的fd_table传递给子进程
void task_dup_fd_table(Task *child, Task *parent)
{
    for (int i = 0; i < MAX_FD; i++) {
        child->fd_table[i] = parent->fd_table[i];
        if (child->fd_table[i]) {
            child->fd_table[i]->ref_cnt++;
        }
    }
}

//将进程的fd_table置空
void task_close_all_files(Task *t)
{
    for (int i = 0; i < MAX_FD; i++) {
        if (t->fd_table[i]) {
            t->fd_table[i]->ref_cnt--;
            t->fd_table[i] = NULL;
        }
    }
}


long sys_close_fd(int fd)
{
    Task *t = task_current();
    if (fd < 0 || fd >= MAX_FD) return -1;
    File *f = t->fd_table[fd];
    if (!f) return -1;

    t->fd_table[fd] = NULL;
    f->ref_cnt--;
    // 暂时不去释放 inner，等接上 easy-fs 再完善
    return 0;
}