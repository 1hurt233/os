#include "userlib.h"

static int cstrlen(const char *s)
{
    int n = 0;
    while (s && s[n]) n++;
    return n;
}

static void ensure_etc_passwd(void)
{
    // setegid02 依赖 getpwnam("nobody")，需要 /etc/passwd
    mkdir("/etc", 0755);

    int fd = open("/etc/passwd", O_CREATE | O_TRUNC | O_WRONLY);
    if (fd < 0) {
        return;
    }

    const char *passwd =
        "root:x:0:0:root:/root:/bin/sh\n"
        "nobody:x:65534:65534:nobody:/:/bin/false\n";
    write(fd, passwd, (size_t)cstrlen(passwd));
    close(fd);
}

static void ensure_tmp(void)
{
    // LTP 框架默认用 /tmp 做临时目录根（mkdtemp("/tmp/LTP_...")）
    // 若 /tmp 不存在，会导致大量用例在 setup 阶段直接 TBROK。
    (void)mkdir("/tmp", 0777);
}

static void print_line3(const char *a, const char *b, const char *c)
{
    puts(a);
    puts(b);
    puts(c);
}

static const char *base_name(const char *path)
{
    const char *last = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/') last = p + 1;
    }
    return last;
}

static void print_run_case(const char *name)
{
    print_line3("RUN LTP CASE ", name, "\n");
}

static void print_end_case(const char *name, int ret)
{
    if (ret == 0) {
        puts("FAIL LTP CASE ");
    } else {
        puts("ERROR LTP CASE ");
    }
    puts(name);
    puts(" : ");
    print_int(ret);
    puts("\n");
}

static int run_case(const char *path)
{
    const char *name = base_name(path);

    print_run_case(name);

    int pid = fork();
    if (pid == 0) {
        if (exec(path) < 0) {
            print_line3("exec ", path, " failed\n");
            exit(127);
        }
        exit(0);
    }

    int wstatus = 0;
    waitpid(pid, &wstatus);
    int ret = (wstatus >> 8) & 0xff;

    print_end_case(name, ret);
    return ret;
}

int main(void)
{
    puts("#### OS COMP TEST GROUP START ltp-musl ####\n");
    ensure_etc_passwd();
    ensure_tmp();

    // LTP 用例推进（易 -> 难）：
    // 1) 先跑 NOW：brk/sbrk 冒烟
    // 2) 再跑第一批 errno/指针检查相关（close/uname/getcwd/chdir）
    // 3) 再跑第二批 fd/dup/dup3/dup2 语义与 errno
    // 4) 再跑第三批 mkdirat/unlinkat/getdents/fstat 负向语义
    // 5) 再跑第四批 nanosleep/getpid/getppid（时间与 fork/共享内存）
    // 6) 再跑第五批 open/pipe/read/write/waitpid（errno/边界语义）
    const char *cases[] = {
        // NOW
        "/musl/ltp/testcases/bin/brk01",
        "/musl/ltp/testcases/bin/sbrk01",
        // EASY
        "/musl/ltp/testcases/bin/close02",
        "/musl/ltp/testcases/bin/uname01",
        "/musl/ltp/testcases/bin/getcwd01",
        "/musl/ltp/testcases/bin/chdir04",
        "/musl/ltp/testcases/bin/writev01",
        "/musl/ltp/testcases/bin/setegid02",
        // dup/dup3/dup2
        "/musl/ltp/testcases/bin/dup01",
        "/musl/ltp/testcases/bin/dup02",
        "/musl/ltp/testcases/bin/dup3_02",
        "/musl/ltp/testcases/bin/dup201",
        "/musl/ltp/testcases/bin/dup04",
        "/musl/ltp/testcases/bin/dup05",
        "/musl/ltp/testcases/bin/dup06",
        "/musl/ltp/testcases/bin/dup07",
        "/musl/ltp/testcases/bin/dup202",
        "/musl/ltp/testcases/bin/dup204",
        "/musl/ltp/testcases/bin/dup205",
        "/musl/ltp/testcases/bin/dup206",
        // mkdirat/unlinkat/getdents/fstat
        "/musl/ltp/testcases/bin/mkdirat01",
        "/musl/ltp/testcases/bin/unlinkat01",
        "/musl/ltp/testcases/bin/getdents02",
        "/musl/ltp/testcases/bin/fstat03",
        // mkdir/unlink
        "/musl/ltp/testcases/bin/mkdir02",
        "/musl/ltp/testcases/bin/mkdir04",
        "/musl/ltp/testcases/bin/mkdir05",
        "/musl/ltp/testcases/bin/unlink05",
        "/musl/ltp/testcases/bin/unlink07",
        "/musl/ltp/testcases/bin/unlink08",
        // nanosleep/getpid/getppid
        "/musl/ltp/testcases/bin/nanosleep01",
        "/musl/ltp/testcases/bin/nanosleep04",
        "/musl/ltp/testcases/bin/nanosleep02",
        "/musl/ltp/testcases/bin/getpid01",
        "/musl/ltp/testcases/bin/getppid01",
        "/musl/ltp/testcases/bin/getpid02",
        "/musl/ltp/testcases/bin/getppid02",
        "/musl/ltp/testcases/bin/gettid01",
        // uid/gid
        "/musl/ltp/testcases/bin/getuid01",
        "/musl/ltp/testcases/bin/getuid03",
        "/musl/ltp/testcases/bin/geteuid01",
        "/musl/ltp/testcases/bin/geteuid02",
        "/musl/ltp/testcases/bin/getgid01",
        "/musl/ltp/testcases/bin/getgid03",
        "/musl/ltp/testcases/bin/getegid01",
        "/musl/ltp/testcases/bin/getegid02",
        // set*uid
        "/musl/ltp/testcases/bin/setuid01",
        "/musl/ltp/testcases/bin/setuid03",
        "/musl/ltp/testcases/bin/setuid04",
        // munmap
        "/musl/ltp/testcases/bin/munmap03",
        // times/dup
        "/musl/ltp/testcases/bin/times01",
        "/musl/ltp/testcases/bin/dup03",
        // open/pipe/read/write/waitpid
        "/musl/ltp/testcases/bin/uname02",
        "/musl/ltp/testcases/bin/getcwd02",
        "/musl/ltp/testcases/bin/waitpid03",
        "/musl/ltp/testcases/bin/waitpid04",
        "/musl/ltp/testcases/bin/open03",
        "/musl/ltp/testcases/bin/open01",
        "/musl/ltp/testcases/bin/open09",
        "/musl/ltp/testcases/bin/open04",
        "/musl/ltp/testcases/bin/open02",
        "/musl/ltp/testcases/bin/open08",
        "/musl/ltp/testcases/bin/open10",
        "/musl/ltp/testcases/bin/openat01",
        "/musl/ltp/testcases/bin/pipe01",
        "/musl/ltp/testcases/bin/pipe03",
        "/musl/ltp/testcases/bin/pipe06",
        "/musl/ltp/testcases/bin/pipe10",
        "/musl/ltp/testcases/bin/pipe11",
        "/musl/ltp/testcases/bin/pipe14",
        "/musl/ltp/testcases/bin/read04",
        "/musl/ltp/testcases/bin/read02",
        "/musl/ltp/testcases/bin/write02",
        "/musl/ltp/testcases/bin/write03",
        NULL,
    };

    for (int i = 0; cases[i]; i++) {
        run_case(cases[i]);
    }

    puts("#### OS COMP TEST GROUP END ltp-musl ####\n");
    return 0;
}
