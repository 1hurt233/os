#include "userlib.h"

int main(void)
{
    int pid = fork();
    if (pid == 0) {
        /* 子进程：exec shell */
        if (exec("ch5b_user_shell\0") < 0) {
            puts("[initproc] exec ch5b_user_shell failed\n");
            exit(-1);
        }
        /* 正常不会返回 */
        exit(0);
    } else if (pid > 0) {
        /* 父进程：专职“收尸” */
        for (;;) {
            int exit_code = 0;
            int w = wait(&exit_code);
            if (w == -1) {
                /* 当前没有僵尸，yield 让出 CPU */
                yield();
                continue;
            }
            puts("[initproc] Released a zombie process, pid=");
            print_int(w);
            puts(", exit_code=");
            print_int(exit_code);
            puts("\n");
        }
    } else {
        puts("[initproc] fork failed\n");
        exit(-1);
    }
    return 0;
}

