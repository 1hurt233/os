#include "userlib.h"

int main(void)
{
    puts("ch5b_forktest: parent pid = ");
    print_int(getpid());
    puts("\n");

    int child1 = fork();
    if (child1 == 0) {
        /* 第一个子进程 */
        puts("child1: pid = ");
        print_int(getpid());
        puts(", exit with 1\n");
        exit(1);
    }

    int child2 = fork();
    if (child2 == 0) {
        /* 第二个子进程 */
        puts("child2: pid = ");
        print_int(getpid());
        puts(", exit with 2\n");
        exit(2);
    }

    /* 父进程：等待两个子进程 */
    int exited = 0;
    while (exited < 2) {
        int code = 0;
        int pid = wait(&code);
        if (pid == -1) {
            /* 暂时没有僵尸，yield 一下 */
            yield();
            continue;
        }
        puts("parent: child ");
        print_int(pid);
        puts(" exited with code ");
        print_int(code);
        puts("\n");
        exited++;
    }

    puts("ch5b_forktest: all children exited\n");
    return 0;
}

