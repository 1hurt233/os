#include "userlib.h"

int main(void)
{
    // 直接切换到 app_run_basic_musl，跑完后系统会因没有其他任务而关机
    if (exec("app_run_basic_musl") < 0) {
        puts("exec app_run_basic_musl failed\n");
        exit(-1);
    }
    return 0; // 不会执行到这里
}
