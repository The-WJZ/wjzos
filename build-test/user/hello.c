/*
 * hello.c — 最小用户态程序 (验证 `run` 命令 / ELF 装载器)
 *
 * 不链接任何 libc: 直接用 int 0x80 调内核的原生 syscall。
 * 必须链接到 0x8000400000 以上 (WJZKERNEL_USER_CODE_BASE), 因为
 * 内核的 ELF 装载器只接受 [0x8000000000, 0x87F0000000) 的用户地址 ——
 * 0x400000 那是内核的直映射区, 装在那里等于把内核当用户程序跑。
 *
 * 构建见 build-test/mkinitrd.sh。
 */

/* syscall 号 (与 main.c 的 syscall_handler 一致) */
#define SYS_WRITE 0
#define SYS_EXIT  1

/* 内核的 WRITE 一次只收 128 字节 (内部 buf[128]), 这里按 100 切 */
#define CHUNK 100

static long sys_write(const char *buf, long len) {
    long ret;

    /* rax=号, rdi=a, rsi=b, rdx=c */
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"((long)SYS_WRITE), "D"(0L), "S"(buf), "d"(len)
                      : "memory", "rcx", "r11");
    return ret;
}

static void sys_exit(int code) {
    __asm__ volatile ("int $0x80"
                      :: "a"((long)SYS_EXIT), "D"((long)code));
    for (;;) { }        /* 不会走到这里 */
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

void _start(void) {
    puts_("hello from userland ELF!\n");
    puts_("我用 int 0x80 直接跟内核说话, 没有 libc。\n");
    puts_("如果你看到这三行, 说明 initrd -> ramfs -> run -> ELF 装载 -> 环3 全通了。\n");
    sys_exit(0);
}
