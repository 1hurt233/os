#include "userlib.h"

// 执行 /glibc/basic 下的所有测例
static void run_glibc_basic_suite(void)
{
    const char *tests[] = {
        "brk",
        "chdir",
        "clone",
        "close",
        "dup2",
        "dup",
        "execve",
        "exit",
        "fork",
        "fstat",
        "getcwd",
        "getdents",
        "getpid",
        "getppid",
        "gettimeofday",
        "mkdir_",
        "mmap",
        "mount",
        "munmap",
        "openat",
        "open",
        "pipe",
        "read",
        "sleep",
        "times",
        "umount",
        "uname",
        "unlink",
        "wait",
        "waitpid",
        "write",
        "yield",
        NULL,
    };

    puts("#### OS COMP TEST GROUP START basic-glibc ####\n");

    for (int i = 0; tests[i]; i++) {
        const char *name = tests[i];

        // 拼出 /glibc/basic/<name>
        char path[64];
        int pos = 0;
        const char *prefix = "/glibc/basic/";
        for (const char *p = prefix; *p && pos + 1 < (int)sizeof(path); p++) {
            path[pos++] = *p;
        }
        for (const char *p = name; *p && pos + 1 < (int)sizeof(path); p++) {
            path[pos++] = *p;
        }
        path[pos] = '\0';

        puts("Testing ");
        puts(path);
        puts(" ...\n");

        int pid = fork();
        if (pid == 0) {
            if (exec(path) < 0) {
                puts("exec failed, exit\n");
                exit(-1);
            }
            exit(0);
        }

        int code = 0;
        waitpid(pid, &code);
    }

    puts("#### OS COMP TEST GROUP END basic-glibc ####\n");
}

int main(void)
{
    run_glibc_basic_suite();
    return 0;
}

