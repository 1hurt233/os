#include "userlib.h"

int main(void)
{
    puts("ch5b_exit: pid = ");
    print_int(getpid());
    puts(", going to exit with code 123\n");
    exit(123);
    return 0;
}

