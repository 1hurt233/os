#include "userlib.h"
//app_test_open
int main(void)
{
    int fd = open("foo.txt", O_RDONLY);
    if (fd < 0) {
        print("open foo.txt failed, ret = ");
        print_int(fd);
        print("\n");
    } else {
        print("open foo.txt success, fd = ");
        print_int(fd);
        print("\n");
        close(fd);
    }
    return 0;
}


