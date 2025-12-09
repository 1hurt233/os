#include "userlib.h"
//ch5b_forktest_simple
int main(void)
{
    /* 1. 先在没有子进程时调用 wait，应该直接返回 -1 */
    int dummy = 0;
    int w = wait(&dummy);
    if (w == -1) {
        puts("sys_wait without child process test passed!\n");
    } else {
        puts("sys_wait without child process test FAILED!\n");
    }

    /* 2. 打印父进程 pid */
    int parent_pid = getpid();
    puts("parent start, pid = ");
    print_int(parent_pid);
    puts("!\n");

    /* 3. fork 一个子进程 */
    int child = fork();
    if (child == 0) {
        /* 子进程逻辑 */
        puts("hello child process!\n");
        /* 退出码 100 */
        exit(100);
    } else if (child > 0) {
        /* 父进程逻辑 */
        puts("ready waiting on parent process!\n");
        int exit_code = 0;
        int ret = waitpid(child, &exit_code);

        puts("child process pid = ");
        print_int(ret);
        puts(", exit code = ");
        print_int(exit_code);
        puts("\n");

        return 0;
    } else {
        puts("fork failed in ch5b_forktest_simple\n");
        return -1;
    }
    return 0;
}

