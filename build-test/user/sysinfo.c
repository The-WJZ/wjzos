/*
 * sysinfo.c — 第二个"可安装的 app", 用来说明 pkg 装进来的东西是真能跑的
 *
 * 只用两个 syscall:
 *   TIME_GET (21)  rsi = struct timespec*
 *   TASK_SELF(28)  返回值 = pid
 * 没有 libc, 服务端的数字格式化靠自己写。
 */

#define SYS_WRITE 0
#define SYS_EXIT  1
#define SYS_TIME  21
#define SYS_SELF  28

#define CHUNK 100

struct timespec { long tv_sec; long tv_nsec; };

static long sys_write(const char *buf, long len) {
    long ret;
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"((long)SYS_WRITE), "D"(0L), "S"(buf), "d"(len)
                      : "memory", "rcx", "r11");
    return ret;
}

static long sys_self(void) {
    long ret;
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"((long)SYS_SELF)
                      : "memory", "rcx", "r11");
    return ret;
}

static void sys_time(struct timespec *ts) {
    __asm__ volatile ("int $0x80"
                      :: "a"((long)SYS_TIME), "S"(ts)
                      : "memory", "rcx", "r11");
}

static void sys_exit(int code) {
    __asm__ volatile ("int $0x80" :: "a"((long)SYS_EXIT), "D"((long)code));
    for (;;) { }
}

static long strlen_(const char *s) {
    long n = 0;
    while (s[n]) n++;
    return n;
}

static void puts_(const char *s) {
    long n = strlen_(s);
    for (long off = 0; off < n; off += CHUNK) {
        long rest = n - off;
        sys_write(s + off, rest > CHUNK ? CHUNK : rest);
    }
}

static void put_num(long v) {
    char buf[24];
    int i = 0;
    if (v < 0) { buf[i++] = '-'; v = -v; }
    char tmp[20];
    int t = 0;
    if (v == 0) tmp[t++] = '0';
    while (v > 0) { tmp[t++] = (char)('0' + (v % 10)); v /= 10; }
    while (t > 0) buf[i++] = tmp[--t];
    buf[i] = '\0';
    puts_(buf);
}

void _start(void) {
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 0;

    puts_("[sysinfo] 我是从磁盘装进来的程序, 不是 initrd 里带的\n");
    puts_("[sysinfo] pid = ");
    put_num(sys_self());
    puts_("\n");

    sys_time(&ts);
    puts_("[sysinfo] 内核时间: ");
    put_num(ts.tv_sec);
    puts_(" 秒 + ");
    put_num(ts.tv_nsec / 1000000);
    puts_(" 毫秒\n");

    puts_("[sysinfo] 这两个值都来自 syscall, 代码里没有一行 libc\n");
    sys_exit(0);
}
