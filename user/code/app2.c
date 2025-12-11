/* user/app2.c : 简单文件系统测试 */
#include "userlib.h"

int main(void)
{
    const char *name = "testfile";
    const char *msg  = "Hello, file system!\n";

    puts("== file test begin ==\n");

    /* 计算字符串长度（不能用 libc 的 strlen） */
    long len = 0;
    while (msg[len] != '\0') {
        len++;
    }

    /* 1. 以 O_CREATE | O_TRUNC | O_WRONLY 打开（如果不存在就创建，存在就清空） */
    int fd = open(name, O_CREATE | O_TRUNC | O_WRONLY);
    if (fd < 0) {
        puts("open for write failed\n");
        return -1;
    }

    long n = write(fd, msg, (size_t)len);
    puts("write returned ");
    print_int((int)n);
    puts("\n");

    close(fd);

    /* 2. 以只读方式重新打开，读出刚才写入的内容 */
    fd = open(name, O_RDONLY);
    if (fd < 0) {
        puts("open for read failed\n");
        return -1;
    }

    char buf[64];
    n = read(fd, buf, sizeof(buf) - 1);
    if (n < 0) {
        puts("read failed\n");
        close(fd);
        return -1;
    }
    buf[n] = '\0';

    puts("read back: ");
    puts(buf);
    puts("\n");

    close(fd);

    puts("== file test end ==\n");
    return 0;
}

