/*
 * badptr.c — syscall 边界测试 (用户指针校验)
 *
 * 目的: 证明内核不再信任用户递进来的指针。
 *   · 用户给的地址落在内核直映射区 (0x400000) → 必须被拒 (-5), 内核不能崩;
 *   · 缓冲区"开头合法、跨到未映射页" → 必须整体拒, 而不是写一半;
 *   · 合法指针照常工作 (不能把正常功能一起封死)。
 *
 * 构建见 build-test/mkinitrd.sh, 运行: run /bin/badptr.elf
 */

#define SYS_WRITE       0
#define SYS_EXIT        1
#define SYS_TASK_CREATE 2
#define SYS_OPEN        9
#define SYS_CLOSE       10
#define SYS_READ        11
#define SYS_WRITE_FILE  12
#define SYS_TIME        21

#define ERR_INVAL (-5)

#define O_CREAT 0x100
#define O_WRONLY 0x1

#define CHUNK 100

/* 三个参数: rdi=a, rsi=b, rdx=c */
static long sys4(long n, long a, long b, long c) {
    long ret;

    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"(n), "D"(a), "S"(b), "d"(c)
                      : "memory", "rcx", "r11");
    return ret;
}

/* 四个参数: rdi=a, rsi=b, rdx=c, r10=d (open 需要 mode, 所以多一个) */
static long sys5(long n, long a, long b, long c, long d) {
    register long r10 asm("r10") = d;
    long ret;

    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10)
                      : "memory", "rcx", "r11");
    return ret;
}

static long strlen_(const char *s) { long n = 0; while (s[n]) n++; return n; }

static void puts_(const char *s) {
    long n = strlen_(s);
    for (long off = 0; off < n; off += CHUNK) {
        long rest = n - off;
        sys4(SYS_WRITE, 0, (long)(s + off), rest > CHUNK ? CHUNK : rest);
    }
}

static void exit_(int code) {
    sys4(SYS_EXIT, code, 0, 0);
    for (;;) { }
}

/* 内核直映射区地址 —— 用户态绝对不该能碰 */
#define KERNEL_ADDR 0x400000L

static int g_pass = 0, g_total = 0;

static void putn(long v) {
    char s[8];
    int i = 0;

    if (v <= 0) { puts_("0"); return; }
    while (v > 0) { s[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i > 0) { char c[2] = { s[--i], 0 }; puts_(c); }
}

static void check(const char *what, int ok) {
    g_total++;
    if (ok) g_pass++;

    char tail[8];
    tail[0] = '\n'; tail[1] = 0;
    puts_(ok ? "  ok   " : "  FAIL ");
    puts_(what);
    puts_(tail);
}

/* 参数约定 (与 WJZKernel/main.c 的 syscall_handler 一致):
 *   OPEN  : rsi=path, rdx=flags, r10=mode   (rdi 不用)
 *   READ  : rdi=fd,  rsi=buf,  rdx=count
 *   WRITE : rdi=fd,  rsi=buf,  rdx=count
 *   TIME  : rsi=struct timespec*
 *   CREATE: rdi=path */
static long open_(const char *path, long flags) {
    return sys5(SYS_OPEN, 0, (long)path, flags, 0644);
}

void _start(void) {
    char buf[64];
    long ts[2];
    long fd, r;

    puts_("=== syscall 边界测试 ===\n");

    /* 1. open(): 路径指针指向内核内存, 必须拒绝 */
    r = open_((const char *)KERNEL_ADDR, 0x1);
    check("open(内核地址路径) 被拒", r < 0);

    /* 2. open()/read(): 合法路径能开, 但读进内核地址必须被拒 */
    fd = open_("/etc/hello.py", 0x1);
    check("open(合法路径) 成功", fd >= 0);

    r = sys4(SYS_READ, fd, KERNEL_ADDR, 8);
    check("read(目标在内核地址) 被拒", r == ERR_INVAL);

    /* 3. read(): 缓冲开头合法、长度却跨到未映射页 → 整体拒绝, 不写一半 */
    r = sys4(SYS_READ, fd, (long)buf, 16L * 1024 * 1024);
    check("read(跨未映射页的超长缓冲) 被拒", r == ERR_INVAL);

    /* 4. read(): 正常缓冲照常工作 */
    r = sys4(SYS_READ, fd, (long)buf, 8);
    check("read(合法缓冲) 成功", r > 0);
    sys4(SYS_CLOSE, fd, 0, 0);

    /* 5. write(): 源指针在内核地址必须被拒, 文件内容不能被污染 */
    fd = open_("/tmp/bad.txt", O_WRONLY | O_CREAT);
    check("open(/tmp/bad.txt, 创建) 成功", fd >= 0);

    r = sys4(SYS_WRITE_FILE, fd, KERNEL_ADDR, 16);
    check("write(源在内核地址) 被拒", r == ERR_INVAL);

    buf[0] = 'o'; buf[1] = 'k';
    r = sys4(SYS_WRITE_FILE, fd, (long)buf, 2);
    check("write(合法缓冲) 成功", r == 2);

    sys4(SYS_CLOSE, fd, 0, 0);

    /* 6. 写坏的字节确实没进文件 */
    fd = open_("/tmp/bad.txt", 0x1);
    r = sys4(SYS_READ, fd, (long)buf, sizeof(buf) - 1);
    if (r > 0) buf[r] = 0;
    check("被拒的写入没有污染文件", r == 2 && buf[0] == 'o' && buf[1] == 'k');
    sys4(SYS_CLOSE, fd, 0, 0);

    /* 7. task_create(): 内核地址当路径 → 返回 NULL(0), 不能去解引用 */
    r = sys4(SYS_TASK_CREATE, (long)KERNEL_ADDR, 0, 0);
    check("task_create(内核地址路径) 被拒", r == 0);

    /* 8/9. time(): 输出缓冲在内核地址被拒, 合法缓冲能回填 */
    r = sys4(SYS_TIME, 0, KERNEL_ADDR, 0);
    check("time(输出缓冲在内核地址) 被拒", r == ERR_INVAL);

    r = sys4(SYS_TIME, 0, (long)ts, 0);
    check("time(合法缓冲) 成功", r == 0 && ts[0] > 0);

    puts_("---\n通过 ");
    putn(g_pass);
    puts_("/");
    putn(g_total);
    puts_("\n");

    exit_(0);
}
