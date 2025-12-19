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
    puts("#### OS COMP TEST GROUP START ltp-glibc ####\n");
    ensure_etc_passwd();
    ensure_tmp();

    // glibc-ltp 用例推进：与 ltp-musl 保持一致，仅切换路径前缀为 /glibc/ltp
    const char *cases[] = {
        // NOW
        "/glibc/ltp/testcases/bin/brk01",
        "/glibc/ltp/testcases/bin/sbrk01",
        // EASY
        "/glibc/ltp/testcases/bin/close02",
        "/glibc/ltp/testcases/bin/uname01",
        "/glibc/ltp/testcases/bin/getcwd01",
        "/glibc/ltp/testcases/bin/chdir04",
        "/glibc/ltp/testcases/bin/writev01",
        "/glibc/ltp/testcases/bin/setegid02",
        // dup/dup3/dup2
        "/glibc/ltp/testcases/bin/dup01",
        "/glibc/ltp/testcases/bin/dup02",
        "/glibc/ltp/testcases/bin/dup3_02",
        "/glibc/ltp/testcases/bin/dup201",
        "/glibc/ltp/testcases/bin/dup04",
        "/glibc/ltp/testcases/bin/dup05",
        "/glibc/ltp/testcases/bin/dup06",
        "/glibc/ltp/testcases/bin/dup07",
        "/glibc/ltp/testcases/bin/dup202",
        "/glibc/ltp/testcases/bin/dup204",
        "/glibc/ltp/testcases/bin/dup205",
        "/glibc/ltp/testcases/bin/dup206",
        // mkdirat/unlinkat/getdents/fstat
        "/glibc/ltp/testcases/bin/mkdirat01",
        "/glibc/ltp/testcases/bin/unlinkat01",
        "/glibc/ltp/testcases/bin/getdents02",
        "/glibc/ltp/testcases/bin/fstat03",
        // mkdir/unlink
        "/glibc/ltp/testcases/bin/mkdir02",
        "/glibc/ltp/testcases/bin/mkdir04",
        "/glibc/ltp/testcases/bin/mkdir05",
        "/glibc/ltp/testcases/bin/unlink05",
        "/glibc/ltp/testcases/bin/unlink07",
        "/glibc/ltp/testcases/bin/unlink08",
        // nanosleep/getpid/getppid
        "/glibc/ltp/testcases/bin/nanosleep01",
        "/glibc/ltp/testcases/bin/nanosleep04",
        "/glibc/ltp/testcases/bin/nanosleep02",
        "/glibc/ltp/testcases/bin/getpid01",
        "/glibc/ltp/testcases/bin/getppid01",
        "/glibc/ltp/testcases/bin/getpid02",
        "/glibc/ltp/testcases/bin/getppid02",
        "/glibc/ltp/testcases/bin/gettid01",
        // uid/gid
        "/glibc/ltp/testcases/bin/getuid01",
        "/glibc/ltp/testcases/bin/getuid03",
        "/glibc/ltp/testcases/bin/geteuid01",
        "/glibc/ltp/testcases/bin/geteuid02",
        "/glibc/ltp/testcases/bin/getgid01",
        "/glibc/ltp/testcases/bin/getgid03",
        "/glibc/ltp/testcases/bin/getegid01",
        "/glibc/ltp/testcases/bin/getegid02",
        // set*uid
        "/glibc/ltp/testcases/bin/setuid01",
        "/glibc/ltp/testcases/bin/setuid03",
        "/glibc/ltp/testcases/bin/setuid04",
        // munmap
        "/glibc/ltp/testcases/bin/munmap03",
        // times/dup
        "/glibc/ltp/testcases/bin/times01",
        "/glibc/ltp/testcases/bin/dup03",
        // open/pipe/read/write/waitpid
        "/glibc/ltp/testcases/bin/uname02",
        "/glibc/ltp/testcases/bin/getcwd02",
        "/glibc/ltp/testcases/bin/waitpid03",
        "/glibc/ltp/testcases/bin/waitpid04",
        "/glibc/ltp/testcases/bin/open03",
        "/glibc/ltp/testcases/bin/open01",
        "/glibc/ltp/testcases/bin/open09",
        "/glibc/ltp/testcases/bin/open04",
        "/glibc/ltp/testcases/bin/open02",
        "/glibc/ltp/testcases/bin/open08",
        "/glibc/ltp/testcases/bin/open10",
        "/glibc/ltp/testcases/bin/openat01",
        "/glibc/ltp/testcases/bin/pipe01",
        "/glibc/ltp/testcases/bin/pipe03",
        "/glibc/ltp/testcases/bin/pipe06",
        "/glibc/ltp/testcases/bin/pipe10",
        "/glibc/ltp/testcases/bin/pipe11",
        "/glibc/ltp/testcases/bin/pipe14",
        "/glibc/ltp/testcases/bin/read04",
        "/glibc/ltp/testcases/bin/read02",
        "/glibc/ltp/testcases/bin/write02",
        "/glibc/ltp/testcases/bin/write03",
        NULL,
    };

    for (int i = 0; cases[i]; i++) {
        run_case(cases[i]);
    }

    puts("#### OS COMP TEST GROUP END ltp-glibc ####\n");
    return 0;
}

