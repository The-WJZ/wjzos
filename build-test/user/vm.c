/*
 * vm.c — 虚拟机面板 (pkg 仓库里的一个普通 app, 不编进内核)
 *
 * 为什么做成包: 内核里不写死任何 `vm` 子命令。仓库 (/pkg/index) 里有
 * `vm`, 用户 `pkg install vm` 之后它才落到磁盘 /mnt/apps, 重启还在,
 * 想删就 `pkg remove vm`。这就是"app 不写死在系统里"的样子。
 *
 * 它能看的东西只有两样, 但足够说明自己跑在什么虚拟机里:
 *   1. CPUID —— 用户态就能执行, 不需要任何新 syscall。hypervisor 位
 *      (CPUID.1:ECX bit31) 告诉你"在虚拟机里"; 叶子 0x40000000 的
 *      12 字节厂商串还能分出 QEMU/TCG、HVF、KVM、Hyper-V、VMware。
 *   2. VFS —— 读 /etc/welcome.txt, 证明装进来的程序不是只会打印,
 *      也能走内核的文件系统。
 *
 * syscall 只有 WRITE / EXIT / TASK_SELF / VFS_OPEN / VFS_READ / VFS_CLOSE。
 */

#define SYS_WRITE 0
#define SYS_EXIT  1
#define SYS_OPEN  9
#define SYS_CLOSE 10
#define SYS_READ  11
#define SYS_SELF  28

#define CHUNK 100

static long sys_write(const char *buf, long len) {
    long ret;
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"((long)SYS_WRITE), "D"(0L), "S"(buf), "d"(len)
                      : "memory", "rcx", "r11");
    return ret;
}

static long sys_open(const char *path) {
    long ret;
    /* path 走 rsi: 内核 VFS_OPEN 分支是从 b(=rsi) 取字符串的 */
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"((long)SYS_OPEN), "D"(0L), "S"(path), "d"(0L)
                      : "memory", "rcx", "r11");
    return ret;
}

static long sys_read(long fd, char *buf, long len) {
    long ret;
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"((long)SYS_READ), "D"(fd), "S"(buf), "d"(len)
                      : "memory", "rcx", "r11");
    return ret;
}

static long sys_close(long fd) {
    long ret;
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"((long)SYS_CLOSE), "D"(fd)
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

static void put_hex(unsigned long v) {
    char buf[20];
    for (int i = 15; i >= 0; i--) {
        unsigned long d = (v >> (i * 4)) & 0xF;
        buf[15 - i] = (char)(d < 10 ? ('0' + d) : ('a' + d - 10));
    }
    buf[16] = '\0';
    puts_(buf);
}

static void cpuid(unsigned leaf, unsigned sub,
                  unsigned *a, unsigned *b, unsigned *c, unsigned *d) {
    __asm__ volatile ("cpuid"
                      : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d)
                      : "a"(leaf), "c"(sub));
}

/* 12 字节厂商串。两个叶子的寄存器顺序不一样:
 *   CPUID.0       : EBX, EDX, ECX → "GenuineIntel" / "AuthenticAMD"
 *   CPUID.40000000: EBX, ECX, EDX → "TCGTCGTCGTCG" / "KVMKVMKVM" ...
 * 顺序写反就会得到 "AuthcAMDenti" 这种乱码。 */
static void vendor_regs(unsigned x, unsigned y, unsigned z, char out[13]) {
    out[0] = (char)(x & 0xFF); out[1] = (char)((x >> 8) & 0xFF);
    out[2] = (char)((x >> 16) & 0xFF); out[3] = (char)((x >> 24) & 0xFF);
    out[4] = (char)(y & 0xFF); out[5] = (char)((y >> 8) & 0xFF);
    out[6] = (char)((y >> 16) & 0xFF); out[7] = (char)((y >> 24) & 0xFF);
    out[8] = (char)(z & 0xFF); out[9] = (char)((z >> 8) & 0xFF);
    out[10] = (char)((z >> 16) & 0xFF); out[11] = (char)((z >> 24) & 0xFF);
    out[12] = '\0';
}

static void vendor_cpu(unsigned b, unsigned c, unsigned d, char out[13]) {
    vendor_regs(b, d, c, out);
}

static void vendor_hv(unsigned b, unsigned c, unsigned d, char out[13]) {
    vendor_regs(b, c, d, out);
}

static int str_prefix(const char *s, const char *p) {
    while (*p) { if (*s != *p) return 0; s++; p++; }
    return 1;
}

static void show_hypervisor(void) {
    unsigned a, b, c, d;
    cpuid(1, 0, &a, &b, &c, &d);
    int is_vm = (int)((c >> 31) & 1);

    puts_("  虚拟化: ");
    puts_(is_vm ? "在虚拟机里 (CPUID 置了 hypervisor 位)" : "看起来是物理机");
    puts_("\n");

    if (!is_vm) {
        puts_("  后端:   — (没有 hypervisor 厂商叶子)\n");
        return;
    }

    cpuid(0x40000000u, 0, &a, &b, &c, &d);
    char v[13];
    vendor_hv(b, c, d, v);

    puts_("  后端:   ");
    puts_(v);
    puts_("\n");

    puts_("  推断:   ");
    if (str_prefix(v, "TCGTCGTCGTCG")) {
        puts_("QEMU 的 TCG 软件模拟 (UTM 在 x86_64 客户机上的默认后端)\n");
        puts_("          触控要能用, 靠的是 usb-tablet 这类「绝对坐标」HID 设备,\n");
        puts_("          内核侧按 HID 报告描述符解报告, 不套 boot 协议的 3 字节格式。\n");
    } else if (str_prefix(v, "HVFHVFHVFHVF")) {
        puts_("macOS Hypervisor.framework (UTM 的加速后端)\n");
    } else if (str_prefix(v, "KVMKVMKVM")) {
        puts_("KVM (Linux 上的硬件加速)\n");
    } else if (str_prefix(v, "VMwareVMware")) {
        puts_("VMware\n");
    } else if (str_prefix(v, "Microsoft Hv") || str_prefix(v, "MicroSOFT")) {
        puts_("Hyper-V\n");
    } else if (str_prefix(v, "XenVMMXenVMM")) {
        puts_("Xen\n");
    } else if (str_prefix(v, "bhyve bhyve ")) {
        puts_("bhyve\n");
    } else {
        puts_("认不出来的 hypervisor 厂商串\n");
    }
}

static void show_cpu(void) {
    unsigned a, b, c, d;
    cpuid(0, 0, &a, &b, &c, &d);
    char v[13];
    vendor_cpu(b, c, d, v);
    puts_("  CPU 厂商: ");
    puts_(v);
    puts_("   最大基础叶子: ");
    put_num((long)a);
    puts_("\n");

    unsigned maxe;
    cpuid(0x80000000u, 0, &maxe, &b, &c, &d);
    if (maxe >= 0x80000004u) {
        char brand[49];
        for (int i = 0; i < 3; i++) {
            cpuid(0x80000002u + (unsigned)i, 0, &a, &b, &c, &d);
            unsigned regs[4] = { a, b, c, d };
            for (int k = 0; k < 4; k++) {
                brand[i * 16 + k * 4 + 0] = (char)(regs[k] & 0xFF);
                brand[i * 16 + k * 4 + 1] = (char)((regs[k] >> 8) & 0xFF);
                brand[i * 16 + k * 4 + 2] = (char)((regs[k] >> 16) & 0xFF);
                brand[i * 16 + k * 4 + 3] = (char)((regs[k] >> 24) & 0xFF);
            }
        }
        brand[48] = '\0';
        /* 品牌串前面常有多个空格, 跳过 */
        int s = 0;
        while (brand[s] == ' ') s++;
        puts_("  CPU 型号: ");
        puts_(brand + s);
        puts_("\n");
    } else {
        puts_("  CPU 型号: (没有 extended brand 叶子)\n");
    }

    cpuid(1, 0, &a, &b, &c, &d);
    puts_("  特性:     ");
    puts_(((d >> 25) & 1) ? "SSE " : "");
    puts_(((d >> 26) & 1) ? "SSE2 " : "");
    puts_(((c >> 5) & 1) ? "VMX " : "");
    puts_(((c >> 31) & 1) ? "HYPERVISOR" : "");
    puts_("\n");
}

static void show_file(void) {
    long fd = sys_open("/etc/welcome.txt");
    if (fd < 0) {
        puts_("  /etc/welcome.txt: 打不开 (initrd 没带?)\n");
        return;
    }
    char buf[64];
    long n = sys_read(fd, buf, (long)sizeof(buf) - 1);
    sys_close(fd);
    if (n <= 0) {
        puts_("  /etc/welcome.txt: 空文件\n");
        return;
    }
    int i = 0, shown = 0;
    while (i < n && shown < 2 && buf[i] != '\n' && buf[i] != '\0') i++;
    puts_("  文件系统: 读到 /etc/welcome.txt 第一行 (");
    put_num(i);
    puts_(" 字节) → 装进来的 app 不是只会写控制台\n");
}

void _start(void) {
    puts_("\n");
    puts_("== WJZOS 虚拟机面板 ==\n");
    puts_("这个程序是 pkg 装进来的: 内核里没有 vm 命令, 想删就 pkg remove vm。\n\n");

    puts_("  进程 pid: ");
    put_num(sys_self());
    puts_("\n\n");

    show_cpu();
    show_hypervisor();
    show_file();

    puts_("\n  提示: 指针在 UTM 里是绝对坐标设备 (usb-tablet / touch)。\n");
    puts_("        pkg run vm 随时再跑一遍, pkg remove vm 就能删掉。\n\n");

    sys_exit(0);
}

