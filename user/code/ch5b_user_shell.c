#include "userlib.h"

#define LF  0x0a
#define CR  0x0d
#define DL  0x7f
#define BS  0x08

#define LINE_MAX 128

int main(void)
{
    puts("C user shell\n");
    char line[LINE_MAX];
    int len = 0;

    puts(">> ");

    for (;;) {
        int c = getchar();
        if (c < 0) {
            continue;
        }

        if (c == LF || c == CR) {
            /* 回车/换行：执行命令 */
            puts("\n");
            if (len > 0) {
                line[len] = '\0';      // 作为 C 字符串给 exec 用

                int pid = fork();
                if (pid == 0) {
                    /* 子进程：exec 命令 */
                    if (exec(line) < 0) {
                        puts("Error when executing!\n");
                        exit(-4);
                    }
                    /* 正常不会返回 */
                    exit(0);
                } else if (pid > 0) {
                    int exit_code = 0;
                    int exit_pid = waitpid(pid, &exit_code);
                    /* 简单检查：应该等到的就是刚 fork 出来的那个 */
                    puts("Shell: Process ");
                    print_int(exit_pid);
                    puts(" exited with code ");
                    print_int(exit_code);
                    puts("\n");
                } else {
                    puts("fork failed in shell\n");
                }

                len = 0;   // 清空当前命令
            }
            puts(">> ");
        } else if (c == BS || c == DL) {
            /* 退格/删除：删掉一个字符 */
            if (len > 0) {
                /* 光标往回退一格、打印空格覆盖，再退一格 */
                putchar(BS);
                putchar(' ');
                putchar(BS);
                len--;
            }
        } else {
            /* 普通可打印字符 */
            if (len < LINE_MAX - 1) {
                putchar((char)c); // 回显
                line[len++] = (char)c;
            }
            /* 超出长度的直接丢弃 */
        }
    }
    return 0;
}

