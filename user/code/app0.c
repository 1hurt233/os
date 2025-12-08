/* user/time_test.c */
#include "userlib.h"   /* 声明 write/exit/puts/yield */

static long print_num(uint64_t v)
{
    char buf[32];
    int idx = 0;
    if (v == 0) {
        buf[idx++] = '0';
    } else {
        while (v > 0) {
            buf[idx++] = '0' + (v % 10);
            v /= 10;
        }
        // 反转
        for (int l = 0, r = idx - 1; l < r; l++, r--) {
            char t = buf[l];
            buf[l] = buf[r];
            buf[r] = t;
        }
    }
    return write(1, buf, idx);
}

int main() {
    TimeVal tv;
    for (int i = 0; i < 10; i++) {
        if (get_time(&tv) == 0) {
            puts("time: ");
            print_num(tv.sec);
            puts(" s ");
            print_num(tv.usec);
            puts(" us\n");
        } else {
            puts("get_time failed\n");
        }
        yield();
    }
    sys_exit(0);
}
