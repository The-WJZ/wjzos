/*
 * kernel/main.c — WJZOS 微内核入口
 *
 * 启动序列：
 * 1. 初始化内存管理
 * 2. 初始化 VFS
 * 3. 挂载虚拟文件系统 (devfs, procfs, sysfs, tmpfs)
 * 4. 初始化设备驱动
 * 5. 初始化调度器
 * 6. 启动 init 进程
 * 7. 进入调度循环
 */

#include "WJZKernel.h"
#include "gui.h"
#include "gui_proto.h"
#include "net.h"
#include "fb.h"
#include "cursor.h"
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
/* 启动信息 (由 bootloader 传递) */
typedef struct {
    uint64_t mem_base;
    uint64_t mem_size;
    uint64_t initrd_base;
    uint64_t initrd_size;
    char     cmdline[256];
} WJZKernel_boot_info_t;

static WJZKernel_boot_info_t g_boot;

/* ═══════════════════════════════════════════════════════════════
 *  x86 端口 I/O: outb/inb/outw/inw/outl/inl 统一在 WJZKernel.h
 * ═══════════════════════════════════════════════════════════════ */

/* ═══════════════════════════════════════════════════════════════
 *  串口调试输出
 * ═══════════════════════════════════════════════════════════════ */

#define COM1 0x3F8

/* ═══════════════════════════════════════════════════════════════
 *  串口是否存在 (真机排障)
 *
 *  坑: 没有 16550 硬件时 inb(COM1+5) 可能恒返回 0x00, 而
 *  serial_putc 原先用 while(!(inb(COM1+5) & 0x20)); 等 THRE,
 *  bit5 永远为 0 -> 死循环 -> 内核卡死在 kernel_main 开头
 *  (真机实测: 屏幕停在白色 'M' 阶段标记, 永远不出横幅)。
 *  QEMU 必然模拟 16550, 所以这个问题在仿真里永远测不出来。
 *
 *  对策: init 时用回环模式自检一次, 没硬件就彻底跳过串口。
 *  最坏情况只是失去调试输出, 绝不能拖垮启动。
 * ═══════════════════════════════════════════════════════════════ */
static int g_serial_ready = 0;
static int g_browser_mode = 0;      /* qemu-wasm 静态网页模式: COM1 发帧, COM2 收输入 */

static void serial_init(void) {
    /* x86 串口初始化 */
    outb(COM1 + 1, 0x00);  /* 禁用中断 */
    outb(COM1 + 3, 0x80);  /* 启用 DLAB */
    outb(COM1 + 0, 0x03);  /* 波特率低字节 38400 */
    outb(COM1 + 1, 0x00);  /* 波特率高字节 */
    outb(COM1 + 3, 0x03);  /* 8N1 */
    outb(COM1 + 2, 0xC7);  /* FIFO */
    outb(COM1 + 4, 0x0B);  /* IRQ 启用 */

    /* 回环自检: 置 MCR 回环位, 写进去读得回来才算有真硬件。
     * 不存在的端口读回 0x00/0xFF, 都 != 0xAE。 */
    outb(COM1 + 4, 0x1E);
    outb(COM1, 0xAE);
    g_serial_ready = (inb(COM1) == 0xAE);
    outb(COM1 + 4, 0x0B);
}

void serial_putc(char c) {
    if (!g_serial_ready) return;
    /* 浏览器模式: COM1 专用于二进制帧流, 不再混入内核日志 */
    if (g_browser_mode) return;
    /* 带超时的等待: 硬件状态异常时也不能把内核拖死 */
    for (int i = 0; i < 100000; i++) {
        if (inb(COM1 + 5) & 0x20) break;
    }
    outb(COM1, c);
}

/* ═══════════════════════════════════════════════════════════════
 *  qemu-wasm 浏览器无服务器模式
 *
 *  浏览器端用 qemu-wasm (WebAssembly 版 QEMU, x86_64) 直接运行本 ISO,
 *  不需要任何后端。QEMU 的 VGA 输出在 wasm 版里没有显示前端, 所以这里
 *  自己把线性帧缓冲切成 32x32 图块, 通过 COM1 输出简单的 RLE 帧流;
 *  浏览器把键鼠事件通过 COM2 发回来, 注入现有输入队列。
 *
 *  COM1 -> 浏览器: 启动日志(ASCII) + 握手标记 "\nWJZFB1 w h cols rows\n"
 *                  + 图块记录 [0xF2][idx lo][idx hi][len lo][len hi][payload]
 *  COM2 <- 浏览器: 握手 A5 5A 'W' 'J' 'Z' 'F' 'B' '1'
 *                  键盘 [0x01][ascii]  特殊键 [0x02][code]
 *                  鼠标 [0x03][x lo][x hi][y lo][y hi][buttons][wheel]
 *                  buttons: bit0=左键 bit1=右键 bit2=中键; wheel: 有符号字节, 正=向上
 * ═══════════════════════════════════════════════════════════════ */
/* qemu-wasm 只有一个 stdio 字符设备, COM1 双向复用: 输出帧流, 输入键鼠 */
#define COM2 0x3F8

extern void WJZKernel_fb_mark_all_dirty(void);
extern int  WJZKernel_fb_take_dirty_tile(int idx);
extern void WJZKernel_browser_push_key(unsigned char ch);
extern void WJZKernel_browser_push_mouse_abs(int x, int y, uint32_t buttons, int32_t wheel);

static void serial2_init(void) {
    /* COM2 宏现在指向 COM1 (qemu-wasm 的单 stdio), 初始化已在 serial_init 完成 */
}

static void browser_raw_putc(unsigned char c) {
    if (!g_serial_ready) return;
    for (int i = 0; i < 100000; i++) {
        if (inb(COM1 + 5) & 0x20) break;
    }
    outb(COM1, c);
}

static void browser_raw_puts(const char *s) {
    while (*s) browser_raw_putc((unsigned char)*s++);
}

static void browser_raw_dec(uint32_t v) {
    char tmp[12]; int n = 0;
    if (v == 0) { browser_raw_putc('0'); return; }
    while (v > 0 && n < 11) { tmp[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) browser_raw_putc((unsigned char)tmp[--n]);
}

static unsigned char g_tile_payload[3072];
static unsigned short g_tile_px[1024];
static int g_browser_scan = 0;

/* 串口 RX 中断 (IRQ4): 只负责把 hlt 中的 CPU 叫醒, 真正的协议解析在
 * browser_poll_input() 里做。没有它时, 浏览器发来的唤醒字节只能靠
 * QEMU 的虚拟时钟顺带触发 PIT, 偶尔会卡死 (公网实测停在 198/768 图块)。 */
static void browser_serial_rx_isr(void) { }
static int g_hex_hi = -1;

static void browser_enable(void) {
    g_browser_mode = 1;
    g_hex_hi = -1;
    WJZKernel_fb_mark_all_dirty();
    g_browser_scan = 0;
    WJZKernel_FB *fb = WJZKernel_fb_get();
    uint32_t w = (fb && fb->valid) ? fb->width : 0;
    uint32_t h = (fb && fb->valid) ? fb->height : 0;
    browser_raw_puts("\nWJZFB1 ");
    browser_raw_dec(w); browser_raw_putc(' ');
    browser_raw_dec(h); browser_raw_putc(' ');
    browser_raw_dec((w + 31) / 32); browser_raw_putc(' ');
    browser_raw_dec((h + 31) / 32); browser_raw_putc('\n');
    /* 丢掉握手阶段残留在 RX FIFO 里的裸字节, 避免被当成十六进制输入 */
    for (int i = 0; i < 64; i++) {
        if (!(inb(COM1 + 5) & 0x01)) break;
        (void)inb(COM1);
    }
    /* 打开 16550 RX 中断并放开 PIC 的 IRQ4 屏蔽位 */
    irq_register(4, browser_serial_rx_isr);
    outb(0x21, (unsigned char)(inb(0x21) & ~0x10));
    outb(COM1 + 1, 0x01);
}

static void browser_send_tile(WJZKernel_FB *fb, int idx, int cols) {
    int tx = idx % cols, ty = idx / cols;
    int x0 = tx * 32, y0 = ty * 32;
    int tw = (int)fb->width - x0; if (tw > 32) tw = 32;
    int th = (int)fb->height - y0; if (th > 32) th = 32;
    if (tw <= 0 || th <= 0) return;

    int total = tw * th;
    for (int y = 0; y < th; y++) {
        for (int x = 0; x < tw; x++) {
            uint32_t rgb = WJZKernel_fb_getpixel((uint32_t)(x0 + x), (uint32_t)(y0 + y));
            g_tile_px[y * tw + x] = (unsigned short)(
                (((rgb >> 16) & 0xF8) << 8) |
                (((rgb >> 8) & 0xFC) << 3) |
                ((rgb & 0xF8) >> 3));
        }
    }

    int n = 0, i = 0;
    while (i < total) {
        unsigned short c = g_tile_px[i];
        int run = 1;
        while (i + run < total && run < 128 && g_tile_px[i + run] == c) run++;
        g_tile_payload[n++] = (unsigned char)(run - 1);
        g_tile_payload[n++] = (unsigned char)(c & 0xFF);
        g_tile_payload[n++] = (unsigned char)(c >> 8);
        i += run;
    }
    if (n > (int)sizeof(g_tile_payload)) return;

    browser_raw_putc(0xF2);
    browser_raw_putc((unsigned char)(idx & 0xFF));
    browser_raw_putc((unsigned char)((idx >> 8) & 0xFF));
    browser_raw_putc((unsigned char)(n & 0xFF));
    browser_raw_putc((unsigned char)((n >> 8) & 0xFF));
    for (int k = 0; k < n; k++) browser_raw_putc(g_tile_payload[k]);
}

static int g_hs_pos = 0;
/* 供 Rust 桌面在浏览器帧流里打调试控制码: 0xFE + code */
void wjz_ui_dbg(int code) {
    if (!g_browser_mode || !g_serial_ready) return;
    browser_raw_putc(0xFE);
    browser_raw_putc((unsigned char)(code & 0xFF));
}
static unsigned char g_rec[8];
static int g_rec_have = 0, g_rec_need = 0, g_rec_cmd = 0;
static const unsigned char g_hs[8] = { 0xA5, 0x5A, 'W', 'J', 'Z', 'F', 'B', '1' };

static void browser_handle_record(void) {
    if (g_rec_cmd == 0x01) {
        WJZKernel_browser_push_key(g_rec[1]);
    } else if (g_rec_cmd == 0x02) {
        static const unsigned char spec[9] = {
            0, WJZKERNEL_KEY_UP, WJZKERNEL_KEY_DOWN, WJZKERNEL_KEY_LEFT,
            WJZKERNEL_KEY_RIGHT, WJZKERNEL_KEY_PGUP, WJZKERNEL_KEY_PGDN,
            WJZKERNEL_KEY_HOME, WJZKERNEL_KEY_END
        };
        int code = g_rec[1];
        if (code >= 1 && code <= 8) WJZKernel_browser_push_key(spec[code]);
    } else if (g_rec_cmd == 0x03) {
        int x = (int)g_rec[1] | ((int)g_rec[2] << 8);
        int y = (int)g_rec[3] | ((int)g_rec[4] << 8);
        int wheel = (int)(int8_t)g_rec[6];
        if (g_browser_mode) { browser_raw_putc(0xFE); browser_raw_putc((unsigned char)(0x10 | (g_rec[5] & 7))); }
        WJZKernel_browser_push_mouse_abs(x, y, g_rec[5], wheel);
    }
}

static int browser_hex_val(unsigned char c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
    return -1;
}

static void browser_poll_input(void) {
    for (int guard = 0; guard < 512; guard++) {
        unsigned char lsr = inb(COM2 + 5);
        if (!(lsr & 0x01)) break;
        unsigned char raw = inb(COM2);

        /* 握手阶段发裸 8 字节 (不含 0x01, 不受 Ctrl-A mux 影响), 与此前验证过的路径一致 */
        if (!g_browser_mode) {
            unsigned char b = raw;
            if (b == g_hs[g_hs_pos]) {
                g_hs_pos++;
                if (g_hs_pos == 8) { g_hs_pos = 0; browser_enable(); }
            } else {
                g_hs_pos = (b == g_hs[0]) ? 1 : 0;
            }
            continue;
        }

        /* 进入帧流后 qemu-wasm 的 stdio 是带 Ctrl-A (0x01) 转义的 mux 通道, 裸二进制会被吞字节.
         * 所以浏览器侧把协议字节编码成两位 ASCII 十六进制, 内核在这里还原. */
        int hv = browser_hex_val(raw);
        if (hv < 0) {
            /* 任意非十六进制字节都是同步分隔符: 丢弃半截 nibble 和未完成的记录,
             * 这样浏览器在帧头之后塞进来的 '!' 能把握手残留的原始字节彻底隔开。 */
            g_hex_hi = -1;
            g_rec_need = 0; g_rec_have = 0; g_rec_cmd = 0;
            continue;
        }
        if (g_hex_hi < 0) { g_hex_hi = hv; continue; }
        unsigned char b = (unsigned char)((g_hex_hi << 4) | hv);
        g_hex_hi = -1;

        if (g_rec_need == 0) {
            if (b == 0x01 || b == 0x02) { g_rec_cmd = b; g_rec_need = 2; g_rec_have = 1; g_rec[0] = b; }
            else if (b == 0x03)          { g_rec_cmd = b; g_rec_need = 7; g_rec_have = 1; g_rec[0] = b; }
        } else {
            g_rec[g_rec_have++] = b;
            if (g_rec_have >= g_rec_need) {
                browser_handle_record();
                g_rec_need = 0; g_rec_have = 0; g_rec_cmd = 0;
            }
        }
    }
}

void WJZKernel_browser_tick(void) {
    browser_poll_input();
    if (!g_browser_mode) return;
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) return;

    /* 心跳 ACK 放在本 tick 最前面: 这样它后面紧跟图块字节, QEMU 会把它一起冲出串口;
     * 若放末尾, 最后一个字节会卡在 QEMU 的 UART 里睡大觉。 */
    browser_raw_putc(0xF4);

    int cols = (int)(fb->width + 31) / 32;
    int rows = (int)(fb->height + 31) / 32;
    int total = cols * rows;
    if (total > 64 * 64) total = 64 * 64;

    int sent = 0;
    /* 一次 tick 多推几块: 每次 hlt/wake 往返约几百毫秒, 8 块会把整屏 768 块
     * 拖到 60 秒; 64 块能把桌面首屏和终端切换都压到几秒内。 */
    for (int i = 0; i < total && sent < 64; i++) {
        if (g_browser_scan >= total) g_browser_scan = 0;
        int idx = g_browser_scan++;
        if (!WJZKernel_fb_take_dirty_tile(idx)) continue;
        browser_send_tile(fb, idx, cols);
        sent++;
    }
}

/* 内核日志: 同时上屏 + 串口。
 *
 * 原先这里只写串口, 导致真机上 (串口硬件常缺失) 屏幕从阶段标记
 * 之后一片空白, 后续排障完全没线索。console_putc 内部已经会镜像
 * 一份到串口, 所以这里只调它即可, 不要再单独 serial_putc 一遍。
 * console 未 init 也没关系: g_cx/g_cy 静态初值就是 (0,0), 直接写
 * 0xB8000。
 */
/* 开机日志: 默认静默 (屏幕上只有一行启动提示和一行版本号),
 * settings.conf 里 boot_log=1 才把初始化过程逐条打到屏幕上。
 * 串口不受开关影响, 永远是全量日志, 排障时看串口即可。 */
static int g_klog = 0;

/* 日志字符: 上屏看 g_klog, 串口始终输出 */
static void kputc(char c) {
    if (g_klog) WJZKernel_console_putc(c);
    else        serial_putc(c);
}

static void kprint(const char *s) {
    while (*s) kputc(*s++);
}

/* 错误/警告: 不管 boot_log 开关都上屏 —— 静默也不能把故障藏起来 */
static void kwarn(const char *s) {
    while (*s) WJZKernel_console_putc(*s++);
}

static void kprint_hex(uint64_t val) {
    const char *hex = "0123456789abcdef";
    for (int i = 60; i >= 0; i -= 4)
        kputc(hex[(val >> i) & 0xf]);
}

/* 十进制输出 (parse_multiboot2 打印 MB 数用) */
static void kprint_dec(uint64_t val) {
    char tmp[21];
    int  n = 0;
    if (val == 0) { kputc('0'); return; }
    while (val > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = (char)('0' + (val % 10));
        val /= 10;
    }
    while (n > 0) kputc(tmp[--n]);
}

/* theme 只影响文本控制台/标签栏: 1 明亮 = 浅底深字, 其他 = 深色。
 * 像素已经画上去的旧字改不了色, 所以切明亮时清屏重来 (串口日志不受影响)。 */
static void apply_theme_from_settings(void) {
    int light = (WJZKernel_settings_boot("theme", 0) == 1);
    WJZKernel_console_set_color(light ? 0 : 7, light ? 15 : 0);
    WJZKernel_term_apply_theme(light);
    if (light) {
        WJZKernel_console_clear();
        kprint("WJZOS " WJZ_VERSION "  ·  明亮主题 (此前的开机日志已清屏, 串口仍保留)\n\n");
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  开机自检 (settings.conf 的 selftest=1 才跑)
 *
 *  只汇总状态, 不修东西: 显示/输入没起来的机器基本也用不了,
 *  磁盘和网络缺了属于"能用但功能少", 所以分开标 通过 / 警告。
 * ═══════════════════════════════════════════════════════════════ */

static void boot_selftest(void) {
    int warn = 0;

    kprint("\n[自检] 开始\n");

    /* 内存: 先报物理可用量; 内核堆是懒初始化的, 这时可能还是 0/0 */
    {
        size_t used = 0, total = 0;
        WJZKernel_heap_stats(&used, &total);
        kprint("[自检] 内存: 物理 ");
        kprint_dec(g_boot.mem_size / (1024 * 1024));
        kprint(" MB");
        if (total) {
            kprint(", 内核堆 ");
            kprint_dec(used / 1024);
            kprint(" / ");
            kprint_dec(total / 1024);
            kprint(" KB");
        }
        kprint("\n");
    }

    /* 显示 */
    {
        WJZKernel_FB *fb = WJZKernel_fb_get();
        kprint("[自检] 显示: ");
        if (fb && fb->valid) {
            kprint_dec(fb->width); kprint("x");
            kprint_dec(fb->height); kprint("x");
            kprint_dec(fb->bpp); kprint(" 通过\n");
        } else {
            kprint("VGA 文本 通过\n");
        }
    }

    /* 输入 */
    {
        int usb = WJZKernel_usb_hid_count();
        kprint("[自检] 输入: PS/2 已初始化, USB HID ");
        kprint_dec((uint64_t)usb);
        kprint(" 个\n");
    }

    /* 磁盘: 没有盘属于"能用但装不了包", 不算警告 */
    {
        if (!WJZKernel_blk_present())
            kprint("[自检] 磁盘: 没有块设备\n");
        else if (WJZKernel_ext2_ready())
            kprint("[自检] 磁盘: ext2 可读 通过\n");
        else
            kprint("[自检] 磁盘: 有块设备但没有 ext2\n");
    }

    /* 网络 */
    {
        const char *nic = WJZKernel_nic_name();
        if (nic && nic[0]) {
            kprint("[自检] 网络: ");
            kprint(nic);
            kprint(" ");
            kprint(WJZKernel_net_ip_str());
            kprint("\n");
        } else {
            kprint("[自检] 网络: 没有可用网卡 (警告)\n");
            warn++;
        }
    }

    kprint("[自检] 结束: ");
    if (warn) { kprint("有 "); kprint_dec((uint64_t)warn); kprint(" 项警告\n\n"); }
    else      kprint("全部通过\n\n");
}

/* ═══════════════════════════════════════════════════════════════
 *  Devfs — 设备文件系统
 * ═══════════════════════════════════════════════════════════════ */

/* /dev/null */
static WJZKernel_ssize_t devnull_read(void *f, void *buf, WJZKernel_size_t cnt,
                                      WJZKernel_off_t off) {
    (void)f; (void)buf; (void)cnt; (void)off;
    return 0;
}
static WJZKernel_ssize_t devnull_write(void *f, const void *buf, WJZKernel_size_t cnt,
                                       WJZKernel_off_t off) {
    (void)f; (void)buf; (void)off;
    return cnt;
}

/* /dev/zero */
static WJZKernel_ssize_t devzero_read(void *f, void *buf, WJZKernel_size_t cnt,
                                      WJZKernel_off_t off) {
    (void)f; (void)off;
    memset(buf, 0, cnt);
    return cnt;
}

/* /dev/urandom */
static WJZKernel_ssize_t devurandom_read(void *f, void *buf, WJZKernel_size_t cnt,
                                         WJZKernel_off_t off) {
    (void)f; (void)off;
    /* 简单 PRNG (后续替换为硬件随机数) */
    static uint64_t seed = 0;
    uint8_t *p = buf;
    for (WJZKernel_size_t i = 0; i < cnt; i++) {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        p[i] = (seed >> 33) & 0xFF;
    }
    return cnt;
}

static WJZKernel_vfs_ops_t devfs_ops = {
    .read = devnull_read,
    .write = devnull_write,
};

/* ═══════════════════════════════════════════════════════════════
 *  Procfs — 进程文件系统
 * ═══════════════════════════════════════════════════════════════ */

/* /proc/self/exe → 当前进程可执行路径 */
/* /proc/[pid]/status → 进程状态 */
/* /proc/[pid]/cmdline → 命令行 */
/* /proc/meminfo → 内存信息 */
/* /proc/stat → CPU 信息 */

static WJZKernel_ssize_t proc_meminfo_read(void *f, void *buf, WJZKernel_size_t cnt,
                                           WJZKernel_off_t off) {
    (void)f;
    /* 从内核内存管理器获取真实数据 (声明在 WJZKernel.h) */
    uint64_t total_kb = WJZKernel_mm_total_pages() * 4;
    uint64_t free_kb = WJZKernel_mm_free_pages_count() * 4;
    char tmp[256];
    int len = snprintf(tmp, sizeof(tmp),
        "MemTotal:       %lu kB\n"
        "MemFree:        %lu kB\n"
        "MemAvailable:   %lu kB\n",
        total_kb, free_kb, free_kb + free_kb / 4);

    /* 按 offset 切片, 到尾返回 0 (否则读循环不结束) */
    if (off < 0 || off >= len) return 0;
    if ((uint64_t)cnt > (uint64_t)(len - off)) cnt = (WJZKernel_size_t)(len - off);
    memcpy(buf, tmp + off, cnt);
    return (WJZKernel_ssize_t)cnt;
}

/* ═══════════════════════════════════════════════════════════════
 *  multiboot2 信息区解析
 *
 *  boot.S 把 GRUB 递来的两个寄存器存进了全局变量:
 *      eax -> multiboot_magic (multiboot2 引导时应为 0x36D76289)
 *      ebx -> multiboot_info  (信息区指针)
 *  但全仓从来没有人读过它们, 于是 g_boot 一直是全 0, mm_init(0, 0)
 *  拿到 0 页内存 —— 整个分配器是死的: 建不了文件节点、建不了进程栈,
 *  终端能起来但 8 条命令全报错。
 *
 *  信息区格式:
 *      [u32 total_size][u32 reserved] 然后一串 8 字节对齐的 tag
 *      每个 tag: [u32 type][u32 size][payload...], type=0 表示结束
 *    type 1 = 基本内存信息: [u32 mem_lower(KB)][u32 mem_upper(KB)]
 *             mem_upper 是**从 1MB 开始**的内存量, 正好对应
 *             mm_init(mem_base=1MB, mem_size=mem_upper*1024)
 *    type 6 = 内存映射表 (更精确, 逐段给出可用/保留区域), 作为兜底
 * ═══════════════════════════════════════════════════════════════ */

extern uint32_t multiboot_magic;
extern void *multiboot_info;

#define MB2_MAGIC          0x36D76289u
#define MB1_MAGIC          0x2BADB002u
#define MB2_TAG_END        0
#define MB2_TAG_CMDLINE    1
#define MB2_TAG_BASIC_MEM  4
#define MB2_TAG_MODULE     3
#define MB2_TAG_MMAP       6
#define MB2_MMAP_AVAILABLE 1

#define MAX_MEM_REGIONS    16

static WJZKernel_mem_region_t g_mem_regions[MAX_MEM_REGIONS];
static int g_mem_region_count;

/* 收一段可用内存: 裁掉低 1MB 和 4GB 以上的部分 (页表只 identity map
 * 了 4GB), 太碎的段丢掉。返回收进来的字节数。 */
static uint64_t add_mem_region(uint64_t base, uint64_t len) {
    if (!len || base >= 0x100000000ULL) return 0;
    if (base < 0x100000) {
        uint64_t cut = 0x100000 - base;
        if (cut >= len) return 0;
        base += cut;
        len -= cut;
    }
    if (len > 0x100000000ULL - base) len = 0x100000000ULL - base;
    if (len < (1ULL << 20)) return 0;

    if (g_mem_region_count < MAX_MEM_REGIONS) {
        g_mem_regions[g_mem_region_count].base = base;
        g_mem_regions[g_mem_region_count].size = len;
        g_mem_region_count++;
    }
    return len;
}

/* 收尾: 兜底 + 统计总量。两种 bootloader 解析完都调它。 */
static void finish_mem_regions(void) {
    if (g_mem_region_count == 0) add_mem_region(0x100000, 64ULL * 1024 * 1024);
    if (g_mem_region_count == 0) {
        /* 连 1MB 以上的可用区都没有: 直接给个最小值, 别让分配器空转 */
        g_mem_regions[0].base = 0x100000;
        g_mem_regions[0].size = 32ULL * 1024 * 1024;
        g_mem_region_count = 1;
    }
    uint64_t sum = 0;
    for (int i = 0; i < g_mem_region_count; i++) sum += g_mem_regions[i].size;
    g_boot.mem_base = g_mem_regions[0].base;
    g_boot.mem_size = sum;
}

/* 开机日志里的内存报告 (console 初始化之后才能打) */
static void report_memory(void) {
    kprint("[内核] 启动协议 ");
    kprint(multiboot_magic == MB1_MAGIC ? "Multiboot 1 (QEMU -kernel)\n"
                                        : "Multiboot 2 (GRUB)\n");
    kprint("[内核] 内存: 可用 ");
    kprint_dec(g_boot.mem_size / (1024 * 1024));
    kprint(" MB (");
    kprint_dec((uint64_t)g_mem_region_count);
    kprint(" 个可用区段)\n");
    /* 每个区段都打出来: 真机排障时能直接看出内存图对不对 */
    for (int i = 0; i < g_mem_region_count; i++) {
        kprint("[内核]   区段 ");
        kprint_hex(g_mem_regions[i].base);
        kprint(" + ");
        kprint_dec(g_mem_regions[i].size / (1024 * 1024));
        kprint(" MB\n");
    }
}

static void parse_multiboot2(void) {
    g_mem_region_count = 0;
    if (multiboot_magic != MB2_MAGIC || multiboot_info == 0) {
        add_mem_region(0x100000, 64ULL * 1024 * 1024);
        finish_mem_regions();
        return;
    }

    uint8_t *info  = (uint8_t *)multiboot_info;
    uint32_t total = *(uint32_t *)info;
    uint8_t *tag   = info + 8;                   /* 头部 8 字节 */
    uint8_t *limit = info + total;

    uint64_t upper_kb = 0;                       /* type 1 */
    uint64_t m_base = 0, m_size = 0;             /* type 6 里最大的段 */

    while (tag + 8 <= limit) {
        uint32_t type = *(uint32_t *)tag;
        uint32_t size = *(uint32_t *)(tag + 4);

        if (type == MB2_TAG_END) break;
        if (size < 8) break;                     /* 坏 tag, 别越界 */

        if (type == MB2_TAG_CMDLINE && size >= 8) {
            const char *s = (const char *)(tag + 8);
            uint32_t n = size - 8;
            if (n >= sizeof(g_boot.cmdline)) n = sizeof(g_boot.cmdline) - 1;
            memcpy(g_boot.cmdline, s, n);
            g_boot.cmdline[n] = '\0';
        } else if (type == MB2_TAG_BASIC_MEM && size >= 16) {
            upper_kb = *(uint32_t *)(tag + 12);
        } else if (type == MB2_TAG_MODULE && size >= 16) {
            /* type 3: [u32 mod_start][u32 mod_end][u32 cmdline][u32 reserved]
             * 第一个 module 就是 initrd (grub.cfg 里的 module2 行)。
             * 以前这个 tag 根本没人看, 于是 initrd 永远是"打出来没人加载"。 */
            if (g_boot.initrd_base == 0) {
                uint32_t mstart = *(uint32_t *)(tag + 8);
                uint32_t mend   = *(uint32_t *)(tag + 12);
                if (mstart && mend > mstart) {
                    g_boot.initrd_base = mstart;
                    g_boot.initrd_size = (uint64_t)(mend - mstart);
                }
            }
        } else if (type == MB2_TAG_MMAP && size >= 16) {
            uint32_t entry_size = *(uint32_t *)(tag + 8);
            if (entry_size >= 24) {
                uint8_t *e    = tag + 16;
                uint8_t *eend = tag + size;
                while (e + entry_size <= eend) {
                    uint64_t base = *(uint64_t *)e;
                    uint64_t len  = *(uint64_t *)(e + 8);
                    uint32_t kind = *(uint32_t *)(e + 16);
                    if (kind == MB2_MMAP_AVAILABLE) {
                        uint64_t got = add_mem_region(base, len);
                        if (got > m_size) { m_base = base; m_size = got; }
                    }
                    e += entry_size;
                }
            }
        }
        tag += (size + 7u) & ~7u;                /* 8 字节对齐推进 */
    }

    /* 没有内存映射表 (太老的 bootloader) 就退回 type 1 的总量 */
    if (g_mem_region_count == 0 && upper_kb > 0)
        add_mem_region(0x100000, upper_kb * 1024ULL);

    finish_mem_regions();
}

/* ═══════════════════════════════════════════════════════════════
 *  Multiboot 1 启动信息 (QEMU -kernel 走这条)
 *
 *  QEMU 只实现了 Multiboot 1, 所以内核里两个头都留着: GRUB 用
 *  multiboot2 命令加载, QEMU 找 0x1BADB002 那个头。这里把 MB1 的
 *  信息区翻译成和 MB2 一样的内部表示 (内存区段 + 帧缓冲)。
 *
 *  MB1 信息区字段偏移 (Multiboot 1.6 规范):
 *      0 flags      4 mem_lower   8 mem_upper(KB, 从 1MB 起)
 *      44 mmap_length  48 mmap_addr
 *      88 framebuffer_addr(u64)  96 pitch  100 width  104 height
 *      108 bpp      109 type(1=RGB)  110 color_info[6]
 *  mmap 每项: u32 size, u64 base, u64 len, u32 type (size 不含自身 4 字节)
 * ═══════════════════════════════════════════════════════════════ */

static void parse_multiboot1(void) {
    g_mem_region_count = 0;

    if (multiboot_info == 0) {
        add_mem_region(0x100000, 64ULL * 1024 * 1024);
        finish_mem_regions();
        return;
    }

    const uint8_t *info = (const uint8_t *)multiboot_info;
    uint32_t flags = *(const uint32_t *)(info + 0);

    /* bit 2: cmdline (QEMU -append / GRUB 都能给) */
    if (flags & (1u << 2)) {
        uint32_t caddr = *(const uint32_t *)(info + 16);
        const char *s = (const char *)(uintptr_t)caddr;
        if (s) {
            uint32_t i = 0;
            while (s[i] && i < sizeof(g_boot.cmdline) - 1) {
                g_boot.cmdline[i] = s[i];
                i++;
            }
            g_boot.cmdline[i] = '\0';
        }
    }

    /* bit 6: mmap 可用 */
    if (flags & (1u << 6)) {
        uint32_t mlen = *(const uint32_t *)(info + 44);
        uint32_t maddr = *(const uint32_t *)(info + 48);
        const uint8_t *p = (const uint8_t *)(uintptr_t)maddr;

        if (p && mlen > 0 && mlen < (1u << 20)) {
            uint32_t off = 0;
            while (off + 4 <= mlen) {
                uint32_t esz = *(const uint32_t *)(p + off);
                if (esz < 20 || off + 4 + esz > mlen) break;
                uint64_t base = *(const uint64_t *)(p + off + 4);
                uint64_t elen = *(const uint64_t *)(p + off + 12);
                uint32_t type = *(const uint32_t *)(p + off + 20);
                if (type == 1) add_mem_region(base, elen);
                off += esz + 4;
            }
        }
    }

    /* bit 0: mem_lower/mem_upper 有效 */
    if (g_mem_region_count == 0 && (flags & 1u)) {
        uint32_t upper_kb = *(const uint32_t *)(info + 8);
        if (upper_kb) add_mem_region(0x100000, (uint64_t)upper_kb * 1024ULL);
    }

    finish_mem_regions();

    /* bit 3: mods_count/mods_addr —— QEMU -kernel 也能带 initrd。
     * 每项 16 字节: [u32 mod_start][u32 mod_end][u32 string][u32 reserved] */
    if (flags & (1u << 3)) {
        uint32_t count = *(const uint32_t *)(info + 20);
        uint32_t addr  = *(const uint32_t *)(info + 24);

        if (count && addr) {
            const uint32_t *m = (const uint32_t *)(uintptr_t)addr;
            if (m[1] > m[0]) {
                g_boot.initrd_base = m[0];
                g_boot.initrd_size = (uint64_t)(m[1] - m[0]);
            }
        }
    }

    /* bit 12: 有帧缓冲信息 (我们在 MB1 头里请求了 1024x768x32) */
    if (flags & (1u << 12)) {
        uint64_t fbaddr = *(const uint64_t *)(info + 88);
        uint32_t pitch  = *(const uint32_t *)(info + 96);
        uint32_t w      = *(const uint32_t *)(info + 100);
        uint32_t h      = *(const uint32_t *)(info + 104);
        uint8_t  bpp    = info[108];
        uint8_t  type   = info[109];

        if (type == 1) {                 /* 1 = direct RGB */
            WJZKernel_fb_init_raw(fbaddr, pitch, w, h, bpp,
                                  info[110], info[111],   /* red pos/size */
                                  info[112], info[113],   /* green */
                                  info[114], info[115]);  /* blue */
        }
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  真机排障: 进入 C 代码后的阶段标记 (白底 = 已进 kernel_main)
 *  与 boot.S 里的 STAGE 宏配套, 屏幕停在哪个颜色即死在哪一步。
 * ═══════════════════════════════════════════════════════════════ */
static void stage_marker(unsigned short bar, unsigned short ch) {
    volatile unsigned short *v = (volatile unsigned short *)0xB8000;
    for (int i = 0; i < 80; i++) v[i] = bar;
    v[0] = ch;
}

/* ═══════════════════════════════════════════════════════════════
 *  内核主函数
 * ═══════════════════════════════════════════════════════════════ */

void kernel_main(void) {
    stage_marker(0x7F20, 0x7F4D);   /* 白 + 'M': 已进 kernel_main */

    /* 先就位帧缓冲, 再清屏: 两种 bootloader 的信息格式不同。
     *   Multiboot 1: QEMU `-kernel` (它只实现了 MB1)
     *   Multiboot 2: GRUB (framebuffer tag type 8)
     * MB1 的内存图/帧缓冲一起在 parse_multiboot1 里解析, 因为帧缓冲
     * 必须赶在 console_init 之前。 */
    if (multiboot_magic == MB1_MAGIC) {
        parse_multiboot1();
    } else {
        WJZKernel_fb_init_from_multiboot2(multiboot_info);
    }
    if (!WJZKernel_fb_get()) {
        /* QEMU -kernel (multiboot1) 不提供 VGA 帧缓冲, 用内核内存里的帧缓冲 */
        WJZKernel_fb_init_software();
    }

    /* 先把屏幕清干净, 否则开机日志会和 SeaBIOS/iPXE 的残留文字叠在一起 */
    WJZKernel_console_init();

    /* 终端标签栏推迟到真正进入终端时（命令行模式或从桌面退回）才初始化，
     * 启动阶段屏幕上只保留开机画面。 */

    /* ── 阶段 0: 串口调试 ── */
    serial_init();
    serial2_init();
    kwarn("WJZOS " WJZ_VERSION "  正在启动...\n");
    kprint("\n");
    kprint("==========================================\n");
    kprint("          WJZOS v" WJZ_VERSION "  自制微内核\n");
    kprint("==========================================\n");
    kprint("\n");

    /* ── 阶段 0: 中断与定时器 (必须在任何 irq_register / sti 之前) ── */
    kprint("[内核] 初始化中断与定时器...\n");
    WJZKernel_idt_init();
    WJZKernel_timer_init();

    /* ── 开机动画: WJZOS 五个大字 + 进度条, 约 1.2 秒 ──
     * 必须排在 timer_init 之后 (排帧靠 timer_sleep_ms), 又在所有上屏日志
     * 之前 (它要独占整块屏幕)。播完后这一屏保留作启动画面。 */
    WJZKernel_boot_animation();
    /* 动画结束后把这一屏留作启动画面: 关掉控制台回显和光标,
     * 内核初始化日志只走串口。否则桌面绘制出来之前会先闪出几秒终端。 */
    WJZKernel_console_caret(0);
    WJZKernel_console_screen_mute(1);

    /* ── 阶段 1: 内存管理 ── */
    kprint("[内核] 解析启动信息...\n");
    /* MB1 的解析在进 kernel_main 时已经做过了 (帧缓冲要先就位),
     * 这里只补 MB2 的内存图。 */
    if (multiboot_magic != MB1_MAGIC) parse_multiboot2();
    report_memory();

    kprint("[内核] 初始化内存管理...\n");
    kprint("[内核] 内存: 页数 ");
    kprint_dec(g_boot.mem_size / WJZKERNEL_PAGE_SIZE);
    kprint("\n");

    /* initrd 是 bootloader 直接放进可用内存里的: 必须在建空闲链之前
     * 登记保留区, 否则每个 1MB 块的链头会写在 initrd 数据上, 之后
     * 这些页还可能被当空闲发出去 —— 解包时读到的是别人的内容。 */
    if (g_boot.initrd_base && g_boot.initrd_size) {
        kprint("[内核] 保留 initrd: ");
        kprint_hex(g_boot.initrd_base);
        kprint(" + ");
        kprint_dec(g_boot.initrd_size / 1024);
        kprint(" KB\n");
        WJZKernel_mm_reserve(g_boot.initrd_base, g_boot.initrd_size);
    }

    /* 按启动信息里的可用区段建链: 真机内存图有空洞, 不能盲写 */
    WJZKernel_mm_init_regions(g_mem_regions, g_mem_region_count);
    kprint("[内核] 内存: 就绪\n");

    /* ── 阶段 2: VFS ── */
    kprint("[内核] 初始化虚拟文件系统...\n");
    WJZKernel_vfs_init();

    /* 挂载虚拟文件系统 */
    /* 先把 ramfs 挂到根目录。find_mount 按最长前缀匹配, 所以 /dev
     * /proc /sys /tmp 这些更长的前缀仍会优先命中各自的文件系统。
     * 以前根目录没有挂载点, 任何以 / 开头但不匹配子挂载点的路径
     * 都会 find_mount 返回 NULL 而打不开。 */
    kprint("[内核] 挂载 ramfs 到根目录\n");
    WJZKernel_vfs_mount("ramfs", "/", NULL);

    kprint("[内核] 挂载 devfs...\n");
    WJZKernel_vfs_mount("devfs", "/dev", NULL);

    kprint("[内核] 挂载 procfs...\n");
    WJZKernel_vfs_mount("procfs", "/proc", NULL);

    kprint("[内核] 挂载 sysfs...\n");
    WJZKernel_vfs_mount("sysfs", "/sys", NULL);

    kprint("[内核] 挂载 tmpfs...\n");
    WJZKernel_vfs_mount("tmpfs", "/tmp", NULL);

    /* ── initrd: 解包到 ramfs ──
     * 必须在驱动初始化之前: 后面几个驱动会吃掉不少内存页, 早点把
     * 文件落盘更稳; 而且 /bin 里有东西之后 shell 才能 run 得起来。 */
    if (g_boot.initrd_base && g_boot.initrd_size) {
        kprint("[内核] 解包 initrd (");
        kprint_dec(g_boot.initrd_size / 1024);
        kprint(" KB) ...\n");
        int nfiles = WJZKernel_initrd_load(g_boot.initrd_base, g_boot.initrd_size);
        if (nfiles <= 0)
            kwarn("[启动] initrd 解包失败, /bin 会是空的\n");
    } else {
        kprint("[内核] initrd: 启动信息里没有 module\n");
    }

    /* ── 读设置: 从这一刻起 boot_log / touch_abs 等才生效 ──
     * 文件在 initrd 或磁盘上, 所以只能等 initrd 解包完之后读; 之前那些
     * 内存/VFS/initrd 的结构性日志压不掉, 也不该压 (出问题时唯一的线索)。 */
    WJZKernel_settings_preload();
    g_klog = WJZKernel_settings_boot("boot_log", 0);

    /* ── 块设备 + 磁盘文件系统 ──
     * 提前到驱动初始化之前: 放在这里, /mnt/settings.conf 里的设置
     * (boot_log 等) 才能连"初始化设备驱动"往后的日志也一起管住。
     * virtio-blk 只依赖 mm + PCI 直接端口访问, 不依赖后续驱动。 */
    {
        int rc = WJZKernel_virtio_blk_init();
        if (rc == 0) {
            kprint("[内核] 块设备: virtio-blk, ");
            kprint_dec(WJZKernel_blk_capacity() / 2);
            kprint(" KB\n");

            int prc = WJZKernel_ext2_probe();
            if (prc == 0) {
                if (WJZKernel_vfs_mount("ext2", "/mnt", NULL) == 0) {
                    kprint("[内核] 磁盘: ext2 已挂载到 /mnt\n");
                    /* 磁盘上有 /mnt/settings.conf 就以它为准 (上次改过的值) */
                    WJZKernel_settings_preload();
                    g_klog = WJZKernel_settings_boot("boot_log", 0);
                    apply_theme_from_settings();
                } else {
                    kwarn("[启动] ext2 挂载失败, 商店装的应用不会保存\n");
                }
            } else {
                kwarn("[启动] 磁盘不是 ext2, 未挂载 (/mnt 不可写)\n");
            }
        } else {
            kprint("[内核] 块设备: 没有 virtio-blk (");
            kprint_dec((unsigned long)(-rc));
            kprint(")\n");
        }
    }

    /* ── ISO 启动盘上的 A/B 内核槽 ──
     * 只有"混合 ISO 当可写 virtio 硬盘"启动时才有启动盘; 光盘启动时
     * boot_dev 为空, 这里静默跳过, 不影响第二档的下载到 /mnt。 */
    {
        int brc = WJZKernel_bootslot_init();
        if (brc == 0) {
            const char *p = strstr(g_boot.cmdline, "wjzos.slot=");
            if (p && (p[11] == 'a' || p[11] == 'b'))
                WJZKernel_bootslot_set_running(p[11]);
            kprint("[内核] A/B 内核槽: 就绪, 当前 ");
            char c[2] = { WJZKernel_bootslot_running(), 0 };
            kprint(c);
            kprint("\n");
        } else if (WJZKernel_blk_boot_dev() >= 0) {
            kprint("[内核] A/B 内核槽: 不可用 (");
            kprint_dec((uint64_t)(-brc));
            kprint(")\n");
        }
    }

    /* ── 账号/统计: 生成设备 ID、开机次数 +1, 写 account.conf ──
     * 放在磁盘挂载之后, /mnt/account.conf 才读得到、也镜像得回去。 */
    WJZKernel_account_boot();

    /* ── 阶段 3: 设备驱动 ── */
    kprint("[内核] 初始化设备驱动...\n");
    WJZKernel_display_t display;
    if (WJZKernel_display_init(&display) == 0) {
        kprint("[内核] 显示: 正常\n");
        WJZKernel_FB *fbx = WJZKernel_fb_get();
        if (fbx && fbx->valid) {
            kprint("[内核] 显示模式: ");
            kprint_dec(fbx->width);
            kprint("x");
            kprint_dec(fbx->height);
            kprint("x");
            kprint_dec(fbx->bpp);
            kprint("\n");
        } else {
            kprint("[内核] 显示模式: VGA 文本\n");
        }
    } else {
        kwarn("[启动] 显示初始化失败, 只有串口输出\n");
    }

    WJZKernel_input_init();
    kprint("[内核] 输入: 正常\n");

    /* PS/2 之外再挂一层 USB HID: 虚拟机 (QEMU/UTM) 把键盘鼠标接在 USB 上,
     * 没有这一层就是"能进系统但一个字也打不进去"。失败不致命。 */
    WJZKernel_usb_init();

    /* 网卡 + 协议栈。没网卡不致命: 浏览器和终端都能照常使用。 */
    {
        int nrc = WJZKernel_net_init();
        if (nrc == 0) {
            kprint("[内核] 网络: ");
            kprint(WJZKernel_nic_name());
            kprint(" ");
            kprint(WJZKernel_net_mac_str());
            kprint(" (");
            kprint(WJZKernel_net_ip_str());
            kprint(")\n");
        } else {
            kwarn("[启动] 没有可用网卡, 商店和浏览器用不了\n");
        }
    }

    /* ── 开机自检 (settings.conf: selftest=1) ──
     * 只是把各子系统的状态汇总成几行, 不做修复; 结果同时受 boot_log 控制。 */
    if (WJZKernel_settings_boot("selftest", 0)) boot_selftest();

    /* ── 阶段 4: 调度器 + 特权级 ── */
    kprint("[内核] 初始化调度器...\n");
    WJZKernel_sched_init();

    /* TSS 必须在任何用户任务之前装好: 环 3 -> 环 0 的栈切换靠它 */
    kprint("[内核] 装载 TSS 与环 3 段描述符...\n");
    WJZKernel_cpu_init();

    /* 把正在执行的内核代码登记成 0 号任务, 这样 shell 被切走后还能
     * 被切回来 (调度的单位不再是"有没有任务", 而是"谁在用 CPU")。 */
    kprint("[内核] 注册 0 号内核任务...\n");
    WJZKernel_task_register_kernel("内核终端");
    kprint("[内核] 用户态: 就绪 (int 0x80)\n");

    /* ── 阶段 5: 内核终端 ──
     * shell 跑在 0 号任务里。它不被抢占 (内核态临界区多), 只有在
     * 主动等待 (例如 user 演示) 时才会切出去。 */
    kprint("[内核] 启动内核终端...\n");
    WJZKernel_cursor_init();

    /* 输入法 (libchewing): 要在控制台/字体就绪之后, 进 shell 之前。
     * 失败不致命 —— 终端照样能用, 只是 Ctrl+Space 打不开中文。 */
    if (WJZKernel_ime_init() == 0) kprint("[内核] 输入法: 就绪 (Ctrl+Space)\n");
    else                             kprint("[内核] 输入法: 不可用\n");

    /* start_mode: 0=桌面 1=命令行 2=上次会话。桌面壳还没做, 所以三种
     * 情况都落到终端; 这里把实际行为明说一下, 免得设置里选了"桌面"却
     * 以为配置没生效。 */
    /* start_mode: 0=桌面 1=命令行 2=上次会话。
     * 桌面已经有了（桌面壳太轻，2 也按桌面走）；只有明确选命令行才跳过。 */
    {
        int sm = WJZKernel_settings_boot("start_mode", 0);
        kprint("[启动] start_mode=");
        kprint(sm == 1 ? "命令行" : (sm == 2 ? "上次会话" : "桌面"));
        kprint("\n");
        if (sm != 1) {
            WJZKernel_desktop();      /* 点桌面上的「终端」会返回这里 */
        }
    }

    /* 启动阶段屏幕一直停留在开机画面上; 现在真要进终端了, 才恢复
     * 控制台输出、初始化终端标签栏并清出干净的终端屏。 */
    WJZKernel_console_screen_mute(0);
    WJZKernel_console_caret(1);
    WJZKernel_console_clear();
    WJZKernel_term_init();
    WJZKernel_cursor_show();

    WJZKernel_shell();

    /* shell 意外返回 */
    kprint("[内核] 终端意外退出!\n");
    WJZKernel_power_action(WJZKERNEL_POWER_POWEROFF);
}

/* ═══════════════════════════════════════════════════════════════
 *  系统调用入口 (int 0x80)
 * ═══════════════════════════════════════════════════════════════ */

/* 由 boot.S 中的 IDT 设置触发。
 *
 * 返回值: 下一个任务该用的栈指针。没切换时原样返回 regs; 退出或让出
 * CPU 时返回别的任务的帧, boot.S 接着出栈 + iretq 就完成了切换。 */
uint64_t syscall_handler(uint64_t *regs) {
    uint64_t self_rsp = (uint64_t)(uintptr_t)regs;

    WJZKernel_task_t *task = WJZKernel_task_current();
    if (!task) return self_rsp;

    /* Linux 兼容任务: 转发到 Linux syscall 翻译层。
     * 处理函数返回 0 表示留在当前任务的帧; 非 0 表示已退出/让出,
     * 返回的是调度器给的下一个任务帧指针。 */
    if (task->is_linux_elf && task->linux_syscall_handler) {
        uint64_t (*fn)(uint64_t *) = (uint64_t (*)(uint64_t *))task->linux_syscall_handler;
        uint64_t next = fn(regs);
        return next ? next : self_rsp;
    }

    /* WJZOS 原生 syscall */
    /* 索引必须与 boot.S syscall_entry 的 push 顺序一致: 那里 rax 最先 push、
     * r15 最后 push, 所以栈上从 rsp (低地址) 起依次是
     * r15,r14,r13,r12,r11,r10,r9,r8,rbp,rdi,rsi,rdx,rcx,rbx,rax。
     * 因此 rax=14, rdi=9, rsi=10, rdx=11, r10=5。 */
    uint64_t n = regs[14];  /* rax = syscall number */
    uint64_t a = regs[9];   /* rdi */
    uint64_t b = regs[10];  /* rsi */
    uint64_t c = regs[11];  /* rdx */
    uint64_t d = regs[5];   /* r10 */
    uint64_t e = regs[7];   /* r8 */

    switch (n) {
    case WJZKERNEL_SYS_WRITE: {   /* 0: 写控制台 (用户演示用) */
        char buf[128];
        int want = (c < sizeof(buf) - 1) ? (int)c : (int)sizeof(buf) - 1;
        int len = WJZKernel_user_read_buf(b, buf, want);
        if (len > 0) WJZKernel_console_puts(buf);
        regs[14] = (uint64_t)(len < 0 ? -1 : len);
        break;
    }

    case WJZKERNEL_SYS_YIELD:     /* 3: 主动让出 CPU */
        return WJZKernel_sched_switch(self_rsp);

    case 1:  /* EXIT */
        WJZKernel_task_exit(task, (int)a);
        /* 自己已经变成僵尸, 不能再回到环 3 —— 立刻切走。
         * (页表和内核栈由父进程 wait 时回收) */
        return WJZKernel_sched_switch(self_rsp);

    case 2: {  /* TASK_CREATE
                * 注意: 绝不能把用户给的指针原样交给 task_create ——
                * task_create 内部会当内核指针去解引用, 用户传个
                * 0x400000 (内核直映射区) 就等于让内核读自己的内存。
                * argv/envp 目前在 task_create 里是 TODO(未传递),
                * 所以这里只把 path 拷进内核缓冲, 其余交 NULL。 */
        char pathbuf[256];
        int plen = WJZKernel_user_read_string(a, pathbuf, (int)sizeof(pathbuf));
        if (plen < 0 || plen == 0) {
            regs[14] = 0;              /* 路径非法: 返回 NULL */
            break;
        }
        regs[14] = (uint64_t)(uintptr_t)WJZKernel_task_create(pathbuf, NULL, NULL);
        break;
    }

    case 9: {  /* VFS_OPEN */
        char pathbuf[256];
        int plen = WJZKernel_user_read_string(b, pathbuf, (int)sizeof(pathbuf));
        if (plen < 0 || plen == 0) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
            break;
        }
        regs[14] = WJZKernel_vfs_open(pathbuf, (int)c, (WJZKernel_mode_t)d);
        break;
    }

    case 10: /* VFS_CLOSE */
        regs[14] = WJZKernel_vfs_close((WJZKernel_fd_t)a);
        break;

    case 11: /* VFS_READ: 整段校验后再让 vfs 往里写 */
        if (c == 0) { regs[14] = 0; break; }
        if (c > 64ULL * 1024 * 1024) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        if (!WJZKernel_user_range_ok(b, c)) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        regs[14] = WJZKernel_vfs_read((WJZKernel_fd_t)a, (void *)(uintptr_t)b,
                                     (WJZKernel_size_t)c);
        break;

    case 12: /* VFS_WRITE: 同理, 校验通过才让 vfs 去读这段用户内存 */
        if (c == 0) { regs[14] = 0; break; }
        if (c > 64ULL * 1024 * 1024) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        if (!WJZKernel_user_range_ok(b, c)) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        regs[14] = WJZKernel_vfs_write((WJZKernel_fd_t)a, (const void *)(uintptr_t)b,
                                      (WJZKernel_size_t)c);
        break;

    case 21: { /* TIME_GET */
        struct timespec ts;
        WJZKernel_timer_realtime(&ts);
        if (WJZKernel_user_write_buf(b, (const char *)&ts, (int)sizeof(ts)) < 0) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
            break;
        }
        regs[14] = 0;
        break;
    }

    case 27: /* POWER */
        WJZKernel_power_action((int)a);
        break;

    case 28: /* TASK_SELF */
        regs[14] = task->pid;
        break;

    /* ── 用户态 GUI 应用需要的系统调用（均由 GUI 合成服务配套） ── */
    case WJZKERNEL_SYS_VFS_LISTDIR: {   /* 13: (path, idx, name, cap, is_dir*) */
        char pathbuf[256];
        if (WJZKernel_user_read_string(a, pathbuf, (int)sizeof(pathbuf)) <= 0 ||
            c == 0 || d > 1024) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
            break;
        }
        char namebuf[128];
        int is_dir = 0;
        int want = (d < sizeof(namebuf)) ? (int)d : (int)sizeof(namebuf);
        int rc = WJZKernel_vfs_listdir(pathbuf, (int)b, namebuf, want, &is_dir);
        if (rc == 0) {
            namebuf[want - 1] = 0;
            int nlen = 0;
            while (namebuf[nlen] && nlen < want - 1) nlen++;
            if (WJZKernel_user_write_buf(c, namebuf, nlen + 1) < 0) {
                regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
                break;
            }
            if (e && WJZKernel_user_write_buf(e, (const char *)&is_dir, (int)sizeof(is_dir)) < 0) {
                regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
                break;
            }
        }
        regs[14] = (uint64_t)rc;
        break;
    }

    case WJZKERNEL_SYS_VFS_ISDIR: {     /* 14: (path) */
        char pathbuf[256];
        if (WJZKernel_user_read_string(a, pathbuf, (int)sizeof(pathbuf)) <= 0) {
            regs[14] = 0;
            break;
        }
        regs[14] = WJZKernel_vfs_is_dir(pathbuf) ? 1 : 0;
        break;
    }

    case WJZKERNEL_SYS_LOAD_FILE: {     /* 15: (path, ubuf, cap, out_len*) */
        char pathbuf[256];
        if (WJZKernel_user_read_string(a, pathbuf, (int)sizeof(pathbuf)) <= 0 ||
            c == 0 || c > 1024ULL * 1024ULL || !WJZKernel_user_range_ok(b, c)) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
            break;
        }
        WJZKernel_fd_t fd = WJZKernel_vfs_open(pathbuf, 0, 0);
        if (fd < 0) { regs[14] = (uint64_t)-1; break; }
        static uint8_t tmp[4096];
        int total = 0;
        int io_err = 0;
        while ((uint64_t)total < c) {
            uint64_t left = c - (uint64_t)total;
            int chunk = left > sizeof(tmp) ? (int)sizeof(tmp) : (int)left;
            WJZKernel_ssize_t got = WJZKernel_vfs_read(fd, tmp, (WJZKernel_size_t)chunk);
            if (got <= 0) break;
            if (WJZKernel_user_write_buf(b + (uint64_t)total, (const char *)tmp, (int)got) < 0) {
                io_err = 1;
                break;
            }
            total += (int)got;
        }
        WJZKernel_vfs_close(fd);
        if (io_err) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        if (total <= 0) { regs[14] = (uint64_t)-2; break; }
        if (d) {
            int out_len = total;
            if (WJZKernel_user_write_buf(d, (const char *)&out_len, (int)sizeof(out_len)) < 0) {
                regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
                break;
            }
        }
        regs[14] = 0;
        break;
    }

    case WJZKERNEL_SYS_SAVE_FILE: {     /* 16: (path, udata, len) */
        extern int wjz_save_file(const char *path, const void *data, int len);
        char pathbuf[256];
        /* 安装包最大 512KB（商店下载缓冲上限）；以前这里只有 64KB 栈外静态缓冲，
         * 导致 240KB 左右的 GUI 应用全部「写盘失败」。按实际长度临时分配，写完释放。 */
        if (c == 0 || c > 512 * 1024 ||
            WJZKernel_user_read_string(a, pathbuf, (int)sizeof(pathbuf)) <= 0 ||
            !WJZKernel_user_range_ok(b, c)) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
            break;
        }
        uint8_t *savebuf = (uint8_t *)malloc((size_t)c);
        if (!savebuf) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_NOMEM;
            break;
        }
        if (WJZKernel_user_read_buf_strict(b, (char *)savebuf, (int)c) < 0) {
            free(savebuf);
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
            break;
        }
        int save_rc = wjz_save_file(pathbuf, savebuf, (int)c);
        free(savebuf);
        regs[14] = (uint64_t)save_rc;
        break;
    }

    case WJZKERNEL_SYS_EXT2_READY:      /* 17 */
        regs[14] = WJZKernel_ext2_ready() ? 1 : 0;
        break;

    case WJZKERNEL_SYS_SETTINGS_GET: {  /* 18: (key, def) */
        char key[64];
        if (WJZKernel_user_read_string(a, key, (int)sizeof(key)) <= 0) {
            regs[14] = (uint64_t)b;
            break;
        }
        regs[14] = (uint64_t)WJZKernel_settings_live(key, (int)b);
        break;
    }

    case WJZKERNEL_SYS_SETTINGS_SET: {  /* 19: (key, val) */
        char key[64];
        if (WJZKernel_user_read_string(a, key, (int)sizeof(key)) <= 0) {
            regs[14] = (uint64_t)-1;
            break;
        }
        regs[14] = (uint64_t)WJZKernel_settings_set(key, (int)b);
        break;
    }

    case WJZKERNEL_SYS_ACCOUNT_GET: {   /* 20: (kind, ubuf, cap) */
        const char *s = "";
        int is_int = 0, iv = 0;
        if (a == 0) s = WJZKernel_account_device();
        else if (a == 1) { is_int = 1; iv = WJZKernel_account_registered() ? 1 : 0; }
        else if (a == 2) s = WJZKernel_account_endpoint();
        char numbuf[16];
        if (is_int) {
            numbuf[0] = iv ? '1' : '0'; numbuf[1] = 0; s = numbuf;
        }
        if (!s) s = "";
        int len = 0;
        while (s[len] && len < 255) len++;
        int cap = (int)c;
        int n = len < cap - 1 ? len : cap - 1;
        if (n > 0 && WJZKernel_user_write_buf(b, s, n + 1) < 0) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
            break;
        }
        regs[14] = (uint64_t)n;
        break;
    }

    case WJZKERNEL_SYS_HTTP_GET: {      /* 29: (url, out, cap, timeout_ms, out_len*) */
        extern int WJZKernel_http_get_timeout(const char *url, char *out, int out_max,
                                              int *out_len, char *err, int err_max, int tmo_ms);
        char url[384];
        if (WJZKernel_user_read_string(a, url, (int)sizeof(url)) <= 0 ||
            c == 0 || c > 4ULL * 1024ULL * 1024ULL || !WJZKernel_user_range_ok(b, c)) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
            break;
        }
        int tmo = (int)d;
        if (tmo <= 0) tmo = 4000;
        int out_len = 0;
        char err[96];
        err[0] = 0;
        /* HTTP 等待期间必须开中断：否则 PIT tick 不前进，网络超时循环永不结束，
         * 桌面壳也会因为拿不到 CPU 而卡在启动动画里。定时器抢占会切回桌面，
         * 网络轮询结束再恢复系统调用入口的关中断状态。 */
        uint64_t rflags;
        __asm__ volatile("pushfq; popq %0" : "=r"(rflags) :: "memory");
        if (!(rflags & 0x200ULL)) __asm__ volatile("sti");
        int rc = WJZKernel_http_get_timeout(url, (char *)(uintptr_t)b, (int)c,
                                            &out_len, err, (int)sizeof(err), tmo);
        if (!(rflags & 0x200ULL)) __asm__ volatile("cli");
        if (rc == 0 && e) {
            if (WJZKernel_user_write_buf(e, (const char *)&out_len, (int)sizeof(out_len)) < 0) {
                regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
                break;
            }
        }
        regs[14] = (uint64_t)rc;
        break;
    }

    case WJZKERNEL_SYS_HTTP_LAST_INFO: { /* 33: (err_buf, cap, redirect_out*) -> 最近状态码 */
        extern int WJZKernel_http_last_status(void);
        extern int WJZKernel_http_last_redirect(void);
        extern void WJZKernel_http_last_err(char *dst, int max);
        int cap = (int)b;
        if (a != 0 && cap > 0 && cap <= 256 && WJZKernel_user_range_ok(a, cap)) {
            char ebuf[96];
            WJZKernel_http_last_err(ebuf, (int)sizeof(ebuf));
            int cpy = (int)strlen(ebuf);
            if (cpy >= cap) cpy = cap - 1;
            if (WJZKernel_user_write_buf(a, ebuf, cpy + 1) < 0) {
                regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
                break;
            }
        }
        if (c != 0 && WJZKernel_user_range_ok(c, (int)sizeof(int))) {
            int rv = WJZKernel_http_last_redirect();
            if (WJZKernel_user_write_buf(c, (const char *)&rv, (int)sizeof(int)) < 0) {
                regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
                break;
            }
        }
        regs[14] = (uint64_t)WJZKernel_http_last_status();
        break;
    }

    case WJZKERNEL_SYS_NOW_MS:          /* 30 */
        regs[14] = WJZKernel_timer_monotonic_ns() / 1000000ULL;
        break;

    case WJZKERNEL_SYS_NET_READY:       /* 31 */
        regs[14] = WJZKernel_net_ready() ? 1 : 0;
        break;

    case WJZKERNEL_SYS_SERVER: {        /* 32: (ubuf, cap) */
        const char *s = WJZKernel_account_endpoint();
        if (!s) s = "";
        int len = 0;
        while (s[len] && len < 255) len++;
        int cap = (int)b;
        if (cap <= 0) { regs[14] = 0; break; }
        int n = len < cap - 1 ? len : cap - 1;
        if (WJZKernel_user_write_buf(a, s, n + 1) < 0) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
            break;
        }
        regs[14] = (uint64_t)n;
        break;
    }

    case WJZKERNEL_SYS_GUI_ATTACH:      /* 40: (app, w, h) */
        regs[14] = (uint64_t)wjz_gui_sys_attach((int)a, (int)b, (int)c);
        break;

    case WJZKERNEL_SYS_GUI_SUBMIT:      /* 41: (sid, user_cmds, len) */
        regs[14] = (uint64_t)wjz_gui_sys_submit((int)a, b, (uint32_t)c);
        break;

    case WJZKERNEL_SYS_GUI_EVENT:       /* 42: (sid, user_ev*, timeout_ms) */
        regs[14] = (uint64_t)wjz_gui_sys_event((int)a, b, (int)c);
        break;

    case WJZKERNEL_SYS_GUI_CLOSE:       /* 43: (sid) */
        regs[14] = (uint64_t)wjz_gui_sys_close((int)a);
        break;

    case WJZKERNEL_SYS_GUI_ARG: {       /* 44: (ubuf, cap) */
        extern int wjz_gui_arg_by_pid(WJZKernel_pid_t pid, char *buf, int cap);
        char argbuf[192];
        int n = wjz_gui_arg_by_pid(task->pid, argbuf, (int)sizeof(argbuf));
        if (n < 0) { regs[14] = (uint64_t)-1; break; }
        int cap = (int)b;
        if (cap <= 0) { regs[14] = 0; break; }
        int cpy = n < cap - 1 ? n : cap - 1;
        if (WJZKernel_user_write_buf(a, argbuf, cpy + 1) < 0) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL;
            break;
        }
        regs[14] = (uint64_t)cpy;
        break;
    }

    case WJZKERNEL_SYS_GUI_NOTE_OPEN: { /* 45: (path) 文件应用请求用备忘录打开文本 */
        char npath[128];
        if (WJZKernel_user_read_string(a, npath, (int)sizeof(npath)) <= 0) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        wjz_gui_request_note(npath);
        regs[14] = 0;
        break;
    }

    case WJZKERNEL_SYS_GUI_NOTE_TAKE: { /* 46: (ubuf, cap) 备忘录取走待打开路径 */
        int cap = (int)b;
        char nbuf[192];
        if (cap <= 0 || cap > (int)sizeof(nbuf)) cap = (int)sizeof(nbuf);
        int n = wjz_gui_take_note(nbuf, cap);
        if (n < 0) { regs[14] = 0; break; }
        if (WJZKernel_user_write_buf(a, nbuf, n + 1) < 0) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        regs[14] = (uint64_t)n;
        break;
    }

    case WJZKERNEL_SYS_GUI_REQUEST: {   /* 47: (app) 应用商店请求桌面切到已安装应用 */
        if (!task || !task->is_user) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        int app = (int)a;
        if (app < 0 || app >= 5) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        wjz_gui_request_app(app);
        regs[14] = 0;
        break;
    }

    case WJZKERNEL_SYS_TLS_VERSION: { extern int WJZKernel_tls_negotiated_version(void); regs[14] = (uint64_t)WJZKernel_tls_negotiated_version(); break; }

    case WJZKERNEL_SYS_MON_INFO: {   /* 48: (ubuf, cap) 只读任务/内存快照 */
        if (c < sizeof(wjz_mon_header_t) || !WJZKernel_user_range_ok(a, c)) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break;
        }
        wjz_mon_header_t h;
        memset(&h, 0, sizeof(h));
        h.task_count   = (uint32_t)WJZKernel_task_count();
        h.total_pages  = (uint32_t)WJZKernel_mm_total_pages();
        h.free_pages   = (uint32_t)WJZKernel_mm_free_pages_count();
        size_t hu = 0, ht = 0;
        WJZKernel_heap_stats(&hu, &ht);
        h.heap_used   = (uint32_t)hu;
        h.heap_total  = (uint32_t)ht;
        if (WJZKernel_user_write_buf(a, (const char *)&h, sizeof(h)) < 0) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break;
        }
        uint64_t off = sizeof(h);
        int n = WJZKernel_task_count();
        for (int i = 0; i < n; i++) {
            WJZKernel_task_t *t = WJZKernel_task_at(i);
            if (!t) continue;
            if (off + sizeof(wjz_mon_task_t) > c) break;
            wjz_mon_task_t e;
            memset(&e, 0, sizeof(e));
            e.pid    = t->pid;
            e.ppid   = t->ppid;
            e.state  = (uint32_t)t->state;
            e.cpu_ms = (uint32_t)(t->cpu_time_ns / 1000000ULL);
            if (t->vm_rss_kb > 0) {
                e.rss_kb = (uint32_t)t->vm_rss_kb;
            } else {
                uint64_t bytes = t->stack_size;
                if (t->brk > t->heap_base) bytes += t->brk - t->heap_base;
                e.rss_kb = (uint32_t)(bytes / 1024);
            }
            strncpy(e.name, t->name, WJZ_MON_TASK_NAME_LEN - 1);
            if (WJZKernel_user_write_buf(a + off, (const char *)&e, sizeof(e)) < 0) break;
            off += sizeof(e);
        }
        regs[14] = off;
        break;
    }

    case WJZKERNEL_SYS_GUI_RUN_PKG: {  /* 49: (app, id) 拉起已安装独立 GUI 包 */
        char idbuf[24];
        if (WJZKernel_user_read_string(b, idbuf, sizeof(idbuf)) <= 0) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break;
        }
        regs[14] = (uint64_t)wjz_gui_run_standalone_pkg((int)a, idbuf, NULL);
        break;
    }
    case WJZKERNEL_SYS_GUI_COMMIT: {  /* 50: (target_app, ubuf, len) 投递 UTF-8 整串 */
        if (!task || !task->is_user) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        regs[14] = (uint64_t)wjz_gui_sys_commit((int)a, b, (int)c);
        break;
    }
    case WJZKERNEL_SYS_GUI_FOCUS_GET:  /* 51: () -> 当前焦点 app id */
        if (!task || !task->is_user) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        regs[14] = (uint64_t)wjz_gui_focus_get();
        break;
    case WJZKERNEL_SYS_GUI_FOCUS_SET:  /* 52: (app) 桌面登记前台焦点 */
        if (!task || !task->is_user) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        wjz_gui_focus_set((int)a);
        regs[14] = 0;
        break;
    case 53: { /* WJZ_SYS_JS_EVAL: (script, out_buf, cap) 运行 /bin/quickjs -e 并捕获输出 */
        if (!task || !task->is_user) { regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break; }
        static char jsscript[12288];
        static char jsout[4096];
        extern void WJZKernel_console_capture_begin(char *buf, int cap);
        extern int WJZKernel_console_capture_end(void);
        if (WJZKernel_user_read_string(a, jsscript, (int)sizeof(jsscript)) <= 0) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break;
        }
        int cap = (int)c;
        if (cap <= 0 || cap > (int)sizeof(jsout) || !WJZKernel_user_range_ok(b, cap)) {
            regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break;
        }
        char *cargv[4];
        cargv[0] = "/bin/quickjs"; cargv[1] = "-e"; cargv[2] = jsscript; cargv[3] = 0;
        WJZKernel_console_capture_begin(jsout, (int)sizeof(jsout));
        WJZKernel_task_t *jt = WJZKernel_task_create("/bin/quickjs", cargv, 0);
        int jn = 0;
        if (jt) {
            WJZKernel_sched_add(jt);
            WJZKernel_task_wait_all();
            jn = WJZKernel_console_capture_end();
        } else {
            WJZKernel_console_capture_end();
            jn = -1;
        }
        if (jn >= 0) {
            if (jn > cap - 1) jn = cap - 1;
            if (WJZKernel_user_write_buf(b, jsout, jn + 1) < 0) {
                regs[14] = (uint64_t)WJZKERNEL_ERR_INVAL; break;
            }
            regs[14] = (uint64_t)jn;
        } else regs[14] = (uint64_t)-1;
        break;
    }
    default:
        regs[14] = WJZKERNEL_ERR_NOSYS;
        break;
    }

    return self_rsp;
}
