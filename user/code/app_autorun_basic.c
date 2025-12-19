#include "userlib.h"

int main(void)
{
    const char *suites[] = {
        "app_run_basic_musl",
        "app_run_basic_glibc",
        "app_run_ltp_musl",
        "app_run_ltp_glibc",
        NULL,
    };

    for (int i = 0; suites[i]; i++) {
        int pid = fork();
        if (pid == 0) {
            if (exec(suites[i]) < 0) {
                puts("exec failed, exit\n");
                exit(-1);
            }
            exit(0);
        }
        int code = 0;
        waitpid(pid, &code);
    }
    return 0;
}
