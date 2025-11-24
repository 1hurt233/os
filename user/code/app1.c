/* user/hello_world.c */
#include "userlib.h"   /* 声明 write/exit/puts/yield */

int main() {
    for (int i = 0; i < 1000000; i++) {
        puts("B");
        // sys_yield();
    }
    sys_exit(0);
}
