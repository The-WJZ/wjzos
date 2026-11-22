/*
 * drivers/usb.c — UHCI 主机控制器 + USB HID (键盘)
 *
 * 为什么要有这个: 内核原本只有 PS/2 输入。QEMU/UTM 这类虚拟机把键盘和
 * 鼠标接到 **USB** 上 (usb-kbd / usb-tablet), 只写 PS/2 驱动的话, 在 UTM
 * 里就是"能进内核但一个字也打不进去"。这里补上最小可用的 UHCI 栈:
 *
 *   · PCI 找 UHCI (class 0x0C / subclass 0x03 / progIF 0x00)
 *   · 建帧列表 + 一个控制队列头 + 一个中断队列头
 *   · 端口复位 → GET_DESCRIPTOR(8) → SET_ADDRESS → 读配置描述符
 *   · 认出 HID 键盘 (class 3 / subclass 1 / protocol 1), SET_CONFIGURATION
 *     → HID SET_PROTOCOL(boot) → 每帧轮询中断 IN 端点
 *
 * 只做全速 (12Mbps) + 控制/中断传输。批量传输、等时传输、集线器、
 * 高速设备 (EHCI) 都不做 —— 这些不是"让键盘能用"所必需的东西。
 *
 * UHCI 的结构体布局 (全部 16/32 字节对齐, 低 4GB 物理地址):
 *   TD:  link | status | token | buffer
 *   QH:  link | element | dword2 | dword3
 * status 的 bit0 是 ACTIVE (1 = 还没做完), 长度在 bit8 起 11 位。
 * token 里 pid 在低 8 位, 设备地址 <<8, 端点 <<15, 翻转位 <<19,
 * 长度 <<21。这些偏移写错了不会"报错", 只会一直是 NAK — 所以下面每步
 * 都把状态打到串口上, 失败时能看出卡在哪。
 */

#include "WJZKernel.h"
#include "pci.h"
#include <stdint.h>
#include <string.h>

/* ── UHCI 寄存器 (IO BAR0) ────────────────────────────────────── */
#define U_USBCMD    0x00
#define U_USBSTS    0x02
#define U_USBINTR   0x04
#define U_FRNUM     0x06
#define U_FLBASE    0x08
#define U_SOFMOD    0x0C
#define U_PORTSC1   0x10
#define U_PORTSC2   0x12

#define CMD_RS      0x0001
#define CMD_HCRESET 0x0002
#define CMD_CF      0x0040

#define STS_HCHALTED 0x0020

#define PORT_CCS    0x0001
#define PORT_CSC    0x0002
#define PORT_PE     0x0004
#define PORT_ENC    0x0008
#define PORT_RD     0x0040   /* bit6: Reset (QEMU/规范), 不是 bit8 */
#define PORT_LSDA   0x0100
#define PORT_RESET  0x0200   /* bit9: Reset 完成标志 */

/* TD 状态位 (UHCI: 状态在 ctrl 高 16 位, 低 11 位是已完成字节数-1) */
#define TD_ACTIVE   0x00800000u
#define TD_STALLED  0x00400000u
#define TD_DBERR    0x00200000u
#define TD_BABBLE   0x00100000u
#define TD_NAK      0x00080000u
#define TD_CRC      0x00040000u
#define TD_BITSTUFF 0x00020000u
#define TD_LEN(s)   (((s) & 0x7FFu) + 1u)

/* PID */
#define PID_SETUP 0x2D
#define PID_IN    0x69
#define PID_OUT   0xE1

typedef struct __attribute__((packed)) {
    uint32_t link;
    uint32_t status;
    uint32_t token;
    uint32_t buffer;
} uhci_td_t;

typedef struct __attribute__((packed)) {
    uint32_t link;
    uint32_t element;
    uint32_t dword2;
    uint32_t dword3;
} uhci_qh_t;

typedef struct {
    int      used;
    int      kind;          /* 1 = 键盘, 2 = 鼠标/数位板 */
    uint8_t  addr;
    uint8_t  ep;
    uint8_t  maxp;
    uint8_t  toggle;
    uint8_t  iface;
    uhci_td_t *td;          /* 常驻的中断 TD */
} uhci_hid_t;

#define UHCI_MAX_HID 4
#define UHCI_TOGGLE_FRAMES 1024

static struct {
    int       present;
    uint32_t  base;         /* 寄存器基址: IO 口或 MMIO 地址 */
    int       io;           /* 1 = base 是 IO 端口 */
    uint32_t *fl;           /* 帧列表 (1024 项) */
    uhci_qh_t *cqh;         /* 控制用队列头 */
    uhci_td_t *ctd;         /* 控制用 TD 数组 (3 个) */
    uhci_qh_t *iqh;
    uint8_t   *buf;         /* 传输缓冲 (4KB) */
    int       hid_count;
} g_u;

static uhci_hid_t g_hid[UHCI_MAX_HID];

/* 控制器要 DMA 的几块内存: 帧列表 / 控制队列头 / 控制 TD / 中断队列头 /
 * 传输缓冲。放在 BSS 里, 物理地址低, 保证控制器能读到。 */
static uint32_t   g_st_fl[1024] __attribute__((aligned(4096)));
static uhci_qh_t  g_st_cqh      __attribute__((aligned(16)));
static uhci_td_t  g_st_ctd[3]   __attribute__((aligned(16)));
static uhci_qh_t  g_st_iqh      __attribute__((aligned(16)));
static uint8_t    g_st_buf[4096] __attribute__((aligned(4096)));
static uhci_td_t  g_st_htd[UHCI_MAX_HID] __attribute__((aligned(16)));
static uhci_qh_t  g_st_hiqh[UHCI_MAX_HID] __attribute__((aligned(16)));

/* ── 寄存器访问 ──────────────────────────────────────────────────
 * 规范上说 UHCI 的寄存器在 BAR0 的 MMIO 里, 但 QEMU 的 PIIX3 UHCI
 * (8086:7020) 实际把寄存器放在 **BAR4 的 IO 口** (info pci 显示
 * "BAR4: I/O at 0xc040 [0xc05f]"), BAR0/1/2/3 全是 0。所以这里两种都支持:
 * g_u.io 为真时用 in/out, 否则按 MMIO 指针读写。 */
static inline void o16(uint32_t off, uint16_t v) {
    if (g_u.io) outw((uint16_t)off, v);
    else *(volatile uint16_t *)(uintptr_t)off = v;
}
static inline void o32(uint32_t off, uint32_t v) {
    if (g_u.io) outl((uint16_t)off, v);
    else *(volatile uint32_t *)(uintptr_t)off = v;
}
static inline uint16_t i16(uint32_t off) {
    if (g_u.io) return inw((uint16_t)off);
    return *(volatile uint16_t *)(uintptr_t)off;
}
static inline uint32_t i32(uint32_t off) {
    if (g_u.io) return inl((uint16_t)off);
    return *(volatile uint32_t *)(uintptr_t)off;
}

static uint32_t phys(const void *p) { return (uint32_t)(uintptr_t)p; }

/* ── 控制器初始化 ─────────────────────────────────────────────── */

static int uhci_start(void) {
    WJZKernel_pci_dev_t dev;
    if (WJZKernel_pci_find(0x0C, 0x03, &dev) != 0) return -1;

    /* 0x0C/0x03 里也有 EHCI, 靠 progIF 区分: 0x00 = UHCI, 0x20 = EHCI */
    if (WJZKernel_pci_read8(dev.bus, dev.dev, dev.func, 0x09) != 0x00) return -2;

    WJZKernel_pci_enable(&dev, 1, 1, 1);

    /* 找一个落地的 BAR。QEMU 的 PIIX3 UHCI 把 0x20 字节寄存器放在
     * BAR4 的 IO 口 (0xc040), BAR0..3 全是 0; 真机/别的虚拟机多半是
     * BAR0 的 MMIO。两种都认: 先挑 IO BAR, 再退回 MMIO BAR。 */
    uint32_t base = 0;
    int io = 0, bar_idx = -1;
    for (int i = 0; i < 6; i++) {
        uint32_t b = dev.bar[i];
        if (b == 0 || b == 0xFFFFFFFFu) continue;
        if (b & 1u) {
            base = b & ~0x1Fu;
            io = 1;
            bar_idx = i;
            break;
        }
    }
    if (!base) {
        for (int i = 0; i < 6; i++) {
            uint32_t b = dev.bar[i];
            if (b == 0 || b == 0xFFFFFFFFu || (b & 1u)) continue;
            base = b & ~0x1Fu;
            io = 0;
            bar_idx = i;
            break;
        }
    }
    if (!base) return -3;

    g_u.base = base;
    g_u.io   = io;

    WJZKernel_console_printf("[usb] UHCI %x:%x BAR%d=%x (%s) base=%x\n",
                             (unsigned)dev.vendor, (unsigned)dev.device,
                             bar_idx, (unsigned)dev.bar[bar_idx],
                             io ? "IO" : "MMIO", (unsigned)g_u.base);

    /* 复位控制器 */
    o16(g_u.base + U_USBCMD, CMD_HCRESET);
    uint64_t spin = 0;
    while (i16(g_u.base + U_USBCMD) & CMD_HCRESET) {
        if (++spin > 2000000ULL) {
            WJZKernel_console_printf("[usb] HCRESET 超时, USBCMD=%x USBSTS=%x\n",
                                     (unsigned)i16(g_u.base + U_USBCMD),
                                     (unsigned)i16(g_u.base + U_USBSTS));
            return -4;
        }
    }
    WJZKernel_console_printf("[usb] HCRESET 完成, USBSTS=%x PORTSC1=%x PORTSC2=%x\n",
                             (unsigned)i16(g_u.base + U_USBSTS),
                             (unsigned)i16(g_u.base + U_PORTSC1),
                             (unsigned)i16(g_u.base + U_PORTSC2));

    /* DMA 用的几块内存直接放内核 BSS (低端物理地址, 控制器一定读得到) */
    g_u.fl  = (uint32_t *)g_st_fl;
    g_u.cqh = &g_st_cqh;
    g_u.ctd = g_st_ctd;
    g_u.iqh = &g_st_iqh;
    g_u.buf = g_st_buf;

    memset(g_u.fl, 0, WJZKERNEL_PAGE_SIZE);
    memset(g_u.cqh, 0, sizeof(uhci_qh_t));
    memset(g_u.ctd, 0, sizeof(uhci_td_t) * 3);
    memset(g_u.iqh, 0, sizeof(uhci_qh_t));
    memset(g_u.buf, 0, 4096);

    /* 帧列表先全部终止, 具体传输时再挂队列头 */
    for (int i = 0; i < UHCI_TOGGLE_FRAMES; i++) g_u.fl[i] = 1;

    /* 队列头: link 终止, element 终止。
     * dword2 的 bit0 是 H (isochronous) 位, 非等时传输必须为 0 ——
     * 早期把它写成 1, 控制器会把队列头当等时传输处理, TD 永远不完成。 */
    g_u.cqh->link = 1;
    g_u.cqh->element = 1;
    g_u.cqh->dword2 = 0;
    g_u.cqh->dword3 = 0;
    g_u.iqh->link = 1;
    g_u.iqh->element = 1;
    g_u.iqh->dword2 = 0;
    g_u.iqh->dword3 = 0;

    o16(g_u.base + U_USBINTR, 0);
    o16(g_u.base + U_FRNUM, 0);
    o32(g_u.base + U_FLBASE, phys(g_u.fl));
    o16(g_u.base + U_SOFMOD, 64);
    o16(g_u.base + U_USBSTS, 0xFFFF);        /* 清状态位 */
    o16(g_u.base + U_USBCMD, CMD_RS | CMD_CF);

    spin = 0;
    while (i16(g_u.base + U_USBSTS) & STS_HCHALTED) {
        if (++spin > 2000000ULL) {
            WJZKernel_console_printf("[usb] 控制器起不来, USBSTS=%x USBFRNUM=%x\n",
                                     (unsigned)i16(g_u.base + U_USBSTS),
                                     (unsigned)i16(g_u.base + U_FRNUM));
            return -6;
        }
    }

    g_u.present = 1;
    WJZKernel_console_printf("[usb] 控制器就绪, USBSTS=%x FLBASE=%x FRNUM=%x CMD=%x\n",
                             (unsigned)i16(g_u.base + U_USBSTS),
                             (unsigned)i32(g_u.base + U_FLBASE),
                             (unsigned)i16(g_u.base + U_FRNUM),
                             (unsigned)i16(g_u.base + U_USBCMD));
    WJZKernel_timer_sleep_ms(20);
    WJZKernel_console_printf("[usb] 20ms 后 FRNUM=%x USBSTS=%x\n",
                             (unsigned)i16(g_u.base + U_FRNUM),
                             (unsigned)i16(g_u.base + U_USBSTS));
    return 0;
}

/* ── 底层传输 ─────────────────────────────────────────────────── */

static int uhci_wait_td(volatile uhci_td_t *td, int ms) {
    uint64_t deadline = WJZKernel_timer_monotonic_ns() + (uint64_t)ms * 1000000ull;
    uint64_t spins = 0;
    while (td->status & TD_ACTIVE) {
        /* 开机早期时钟中断可能还没跑起来, monotonic 一直是 0, 只靠
         * 时间判断会死等 —— 再加一个自旋上限兜底。 */
        if (WJZKernel_timer_monotonic_ns() > deadline) return -1;
        if (++spins > 8000000ULL) return -1;
        __asm__ volatile("pause");
    }
    return 0;
}

static void uhci_fl_clear(void) {
    for (int i = 0; i < UHCI_TOGGLE_FRAMES; i++) g_u.fl[i] = 1;
}

/* 控制传输: setup(8字节) + 可选数据 + 状态阶段 */
static void uhci_arm_interrupt(uhci_hid_t *h);

static int uhci_control(uint8_t addr, const uint8_t *setup,
                        void *data, int len, int in) {
    memset(g_u.ctd, 0, sizeof(uhci_td_t) * 3);

    uint8_t *sbuf = g_u.buf;               /* 0..7: setup 包 */
    memcpy(sbuf, setup, 8);

    uint8_t *dbuf = g_u.buf + 64;          /* 数据放在后面 */

    /* TD0: SETUP (8 字节, OUT)
     * 注意 UHCI 的 token 长度字段是"字节数 - 1"(0x7FF 表示 0 字节),
     * Linux/QEMU 都是这么理解的。这里之前直接把 8 写进去, 控制器会按
     * 9 字节发 SETUP, 设备直接 STALL —— 枚举全挂。 */
    g_u.ctd[0].link   = phys(&g_u.ctd[1]);
    g_u.ctd[0].status = TD_ACTIVE;
    g_u.ctd[0].token  = PID_SETUP | ((uint32_t)addr << 8) | (0u << 15) |
                        (0u << 19) | (7u << 21);
    g_u.ctd[0].buffer = phys(sbuf);

    int ntd = 1;
    int data_idx = -1;
    if (len > 0) {
        data_idx = ntd++;
        if (len > 2048) len = 2048;
        memset(dbuf, 0, (size_t)len);
        g_u.ctd[data_idx].status = TD_ACTIVE;
        g_u.ctd[data_idx].token  = (in ? PID_IN : PID_OUT) |
                                   ((uint32_t)addr << 8) | (0u << 15) |
                                   (1u << 19) | ((uint32_t)(len - 1) << 21);
        g_u.ctd[data_idx].buffer = phys(dbuf);
    }

    /* 状态阶段: IN 方向用 OUT 0 长度, 反之用 IN 0 长度 */
    int st = ntd++;
    g_u.ctd[st].status = TD_ACTIVE;
    g_u.ctd[st].token  = (in ? PID_OUT : PID_IN) |
                         ((uint32_t)addr << 8) | (0u << 15) |
                         (1u << 19) | (0x7FFu << 21);
    g_u.ctd[st].buffer = phys(g_u.buf + 32);
    g_u.ctd[st].link   = 1;

    if (data_idx >= 0) g_u.ctd[data_idx].link = phys(&g_u.ctd[st]);

    /* 挂到控制队列头 (标准做法: 帧列表 -> QH -> TD 链) */
    g_u.cqh->element = phys(&g_u.ctd[0]);
    for (int i = 0; i < UHCI_TOGGLE_FRAMES; i++)
        g_u.fl[i] = phys(g_u.cqh) | 0x2;

    __asm__ volatile("mfence" ::: "memory");
    o16(g_u.base + U_FRNUM, 0);

    int rc = 0;
    if (uhci_wait_td(&g_u.ctd[0], 60) != 0) rc = -1;
    if (rc == 0 && data_idx >= 0 && uhci_wait_td(&g_u.ctd[data_idx], 60) != 0) rc = -1;
    if (rc == 0 && uhci_wait_td(&g_u.ctd[st], 60) != 0) rc = -1;

    if (rc != 0)
        WJZKernel_console_printf("[usb] TD 超时: setup=%x data=%x status=%x\n",
                                 (unsigned)g_u.ctd[0].status,
                                 (unsigned)g_u.ctd[data_idx >= 0 ? data_idx : 0].status,
                                 (unsigned)g_u.ctd[st].status);

    uhci_fl_clear();
    g_u.cqh->element = 1;
    /* 控制传输结束会把帧列表清空, 把已启用的 HID 全部重新挂回去 */
    for (int i = 0; i < UHCI_MAX_HID; i++)
        if (g_hid[i].used) { uhci_arm_interrupt(&g_hid[i]); break; }

    for (int i = 0; i < ntd; i++) {
        uint32_t sts = g_u.ctd[i].status;
        if (sts & (TD_STALLED | TD_DBERR | TD_BABBLE | TD_CRC)) {
            WJZKernel_console_printf("[usb] 控制传输错误: td%d status=%x\n",
                                     i, (unsigned)sts);
            rc = -2;
        }
    }

    if (rc == 0 && len > 0 && in && data)
        memcpy(data, dbuf, (size_t)len);
    return rc;
}

/* 标准请求 */
static int usb_get_descriptor(uint8_t addr, uint8_t type, uint8_t idx,
                              void *out, int len) {
    uint8_t setup[8] = { 0x80, 0x06,
                         (uint8_t)(idx), (uint8_t)type,
                         0, 0, (uint8_t)len, (uint8_t)(len >> 8) };
    return uhci_control(addr, setup, out, len, 1);
}

static int usb_set_address(uint8_t addr) {
    uint8_t setup[8] = { 0x00, 0x05, (uint8_t)addr, 0, 0, 0, 0, 0 };
    return uhci_control(0, setup, NULL, 0, 0);
}

static int usb_set_config(uint8_t addr, uint8_t cfg) {
    uint8_t setup[8] = { 0x00, 0x09, (uint8_t)cfg, 0, 0, 0, 0, 0 };
    return uhci_control(addr, setup, NULL, 0, 0);
}

static int usb_hid_set_protocol(uint8_t addr, uint8_t iface, uint8_t proto) {
    uint8_t setup[8] = { 0x21, 0x0B, (uint8_t)proto, 0,
                          (uint8_t)iface, 0, 0, 0 };
    return uhci_control(addr, setup, NULL, 0, 0);
}

/* ── 端口枚举 ─────────────────────────────────────────────────── */

static uint16_t uhci_portsc(int port) {
    return i16(g_u.base + (port == 1 ? U_PORTSC1 : U_PORTSC2));
}

static void uhci_port_write(int port, uint16_t v) {
    o16(g_u.base + (port == 1 ? U_PORTSC1 : U_PORTSC2), v);
}

static int uhci_port_reset(int port) {
    uint16_t sc = uhci_portsc(port);
    if (!(sc & PORT_CCS)) return -1;

    /* 清连接变化位 (写 1 清) */
    if (sc & PORT_CSC) uhci_port_write(port, PORT_CSC);

    /* 复位: 置 Reset(bit6), 等总线复位做完, 再撤, 然后使能 */
    uhci_port_write(port, PORT_RD);
    WJZKernel_timer_sleep_ms(60);
    uhci_port_write(port, (uint16_t)(PORT_RD | PORT_RESET));
    WJZKernel_timer_sleep_ms(20);

    for (int i = 0; i < 20; i++) {
        sc = uhci_portsc(port);
        if (sc & PORT_PE) break;
        uhci_port_write(port, PORT_PE);      /* 使能端口 */
        WJZKernel_timer_sleep_ms(10);
    }
    sc = uhci_portsc(port);
    if (sc & PORT_CSC) uhci_port_write(port, PORT_CSC);
    return (sc & PORT_PE) ? 0 : -2;
}

/* 从配置描述符里找出 HID 接口号 + 端点。
 * 返回 1=键盘 2=鼠标 0=其它/不是 boot 设备 */
static int uhci_parse_config(const uint8_t *cfg, int total,
                             uint8_t *out_iface, uint8_t *out_ep,
                             uint8_t *out_maxp, uint8_t *out_proto) {
    int iface = -1, kind = 0, proto_out = 0;
    int ep = -1, maxp = 0;

    for (int i = 0; i + 2 <= total; ) {
        int blen = cfg[i];
        int type = cfg[i + 1];
        if (blen <= 0) break;

        if (type == 0x04 && blen >= 9) {              /* interface */
            uint8_t alt = cfg[i + 3];
            uint8_t cls = cfg[i + 5], sub = cfg[i + 6], proto = cfg[i + 7];
            if (alt == 0 && cls == 0x03 && sub == 1) {
                iface = cfg[i + 2];
                proto_out = proto;
                /* proto 1 = 键盘, 2 = 鼠标; 0 = 没有 boot 协议
                 * (usb-tablet 这类绝对坐标设备就落在这里) */
                kind = (proto == 1) ? 1 : ((proto == 2) ? 2 : 0);
            } else {
                iface = -1;
            }
        } else if (type == 0x05 && blen >= 7) {        /* endpoint */
            uint8_t ea = cfg[i + 2];
            uint8_t attr = cfg[i + 3] & 0x03;
            uint16_t mps = (uint16_t)(cfg[i + 4] | (cfg[i + 5] << 8));
            if (iface >= 0 && attr == 3 && (ea & 0x80)) {
                ep = ea & 0x0F;
                maxp = mps > 64 ? 64 : (int)mps;
            }
        }
        i += blen;
    }

    if (iface < 0 || ep < 0 || kind == 0) {
        /* 有 HID 接口但没有 boot 协议 (数位板/触控) —— 记一笔, 先不接 */
        if (iface >= 0 && ep >= 0 && proto_out == 0) *out_proto = 0;
        else *out_proto = proto_out;
        return 0;
    }
    *out_iface = (uint8_t)iface;
    *out_ep = (uint8_t)ep;
    *out_maxp = (uint8_t)maxp;
    *out_proto = (uint8_t)proto_out;
    return kind;
}

/* 把每个已启用 HID 的队列头串成一条链, 再挂到每一帧上。
 * 每个 HID 一个自己的队列头 —— 共用一个的话第二个设备会把第一个顶掉。 */
static void uhci_fl_chain(void) {
    uhci_qh_t *head = NULL;
    for (int i = UHCI_MAX_HID - 1; i >= 0; i--) {
        if (!g_hid[i].used) continue;
        uhci_qh_t *q = &g_st_hiqh[i];
        q->link = head ? (phys(head) | 0x2u) : 1u;
        head = q;
    }
    for (int i = 0; i < UHCI_TOGGLE_FRAMES; i++)
        g_u.fl[i] = head ? (phys(head) | 0x2u) : 1u;
    __asm__ volatile("mfence" ::: "memory");
}

/* 给一个中断端点建常驻 TD, 并挂到自己的队列头 + 帧列表 */
static void uhci_arm_interrupt(uhci_hid_t *h) {
    int idx = (int)(h - g_hid);
    if (idx < 0 || idx >= UHCI_MAX_HID) return;
    if (!h->td) h->td = &g_st_htd[idx];
    memset(h->td, 0, sizeof(uhci_td_t));

    uint8_t *rbuf = g_u.buf + 1024 + idx * 128;

    h->td->link   = 1;
    h->td->status = TD_ACTIVE;
    h->td->token  = PID_IN | ((uint32_t)h->addr << 8) | ((uint32_t)h->ep << 15) |
                    ((uint32_t)h->toggle << 19) | (((uint32_t)h->maxp - 1u) << 21);
    h->td->buffer = phys(rbuf);

    uhci_qh_t *q = &g_st_hiqh[idx];
    q->element = phys(h->td);
    q->dword2  = 0;
    q->dword3  = 0;
    uhci_fl_chain();
}

int WJZKernel_usb_hid_count(void) { return g_u.hid_count; }
int WJZKernel_usb_hid_kind(int i) {
    if (i < 0 || i >= UHCI_MAX_HID) return 0;
    return g_hid[i].used ? g_hid[i].kind : 0;
}

/* 轮询一个 HID 设备; 有数据返回长度, 没数据返回 0, 出错 <0 */
int WJZKernel_usb_hid_poll(int idx, uint8_t *out, int max) {
    if (!g_u.present || idx < 0 || idx >= UHCI_MAX_HID) return 0;
    uhci_hid_t *h = &g_hid[idx];
    if (!h->used || !h->td) return 0;

    uint32_t sts = h->td->status;

    if (sts & TD_ACTIVE) return 0;                /* 还在传 */

    if (sts & TD_NAK) {                           /* 设备这次没数据 */
        /* 重新挂到帧列表: 控制器完成一个 TD 后会把队列头的 element 清成
         * 终止符, 不重挂的话只收到第一条报告就再也收不到了 */
        uhci_arm_interrupt(h);
        return 0;
    }

    if (sts & (TD_STALLED | TD_DBERR | TD_BABBLE | TD_CRC)) {
        /* 出错就重新挂, 别把端点卡死 */
        uhci_arm_interrupt(h);
        return -1;
    }

    int len = (int)TD_LEN(sts);
    uint8_t *rbuf = g_u.buf + 1024 + idx * 128;
    if (len > max) len = max;
    if (len > 0) memcpy(out, rbuf, (size_t)len);

    memset(rbuf, 0, 128);
    h->toggle ^= 1;                               /* 中断端点的 DATA0/1 交替 */
    uhci_arm_interrupt(h);
    return len;
}

/* ── 初始化 + 枚举 ────────────────────────────────────────────── */

static int uhci_enum_device(int port, uint8_t addr) {
    int rst = uhci_port_reset(port);
    WJZKernel_console_printf("[usb] 端口 %d 复位: rc=%d PORTSC=%x\n",
                             port, rst, (unsigned)uhci_portsc(port));
    if (rst != 0) return -1;

    uint8_t iface = 0, ep = 0, maxp = 0;

    uint8_t dev8[8];
    memset(dev8, 0, sizeof(dev8));
    if (usb_get_descriptor(0, 1, 0, dev8, 8) != 0) {
        WJZKernel_console_puts("[usb] 读设备描述符(8) 失败\n");
        return -2;
    }
    WJZKernel_console_printf("[usb] dev8: %x.%x class=%x/%x ep0=%x\n",
                             (unsigned)dev8[0], (unsigned)dev8[1],
                             (unsigned)dev8[4], (unsigned)dev8[5],
                             (unsigned)dev8[7]);

    /* 3 = 低 8 位, 5.. 是类; 这里只看是不是 HID (0x03) */
    /* devcls: 0x00 = 每接口自己声明, 0x09 = 设备级 HID (键鼠都是这种) */
    uint8_t devcls = dev8[4];
    if (devcls != 0x00 && devcls != 0x09) return -3;   /* 集线器等先跳过 */

    if (usb_set_address(addr) != 0) return -4;
    WJZKernel_timer_sleep_ms(10);

    uint8_t dev18[18];
    memset(dev18, 0, sizeof(dev18));
    if (usb_get_descriptor(addr, 1, 0, dev18, 18) != 0) return -5;

    uint8_t cfg9[9];
    memset(cfg9, 0, sizeof(cfg9));
    if (usb_get_descriptor(addr, 2, 0, cfg9, 9) != 0) return -6;

    int total = cfg9[2] | (cfg9[3] << 8);
    if (total <= 9 || total > 1024) total = 64;

    uint8_t *cfg = g_u.buf + 2048;
    memset(cfg, 0, 1024);
    if (usb_get_descriptor(addr, 2, 0, cfg, total) != 0) return -7;

    uint8_t proto = 0;
    int kind = uhci_parse_config(cfg, total, &iface, &ep, &maxp, &proto);
    if (kind == 0) {
        if (proto == 0 && ep >= 0)
            WJZKernel_console_puts("[usb] 有 HID 接口但没 boot 协议 (数位板/触控), 暂不启用\n");
        return 0;
    }

    if (usb_set_config(addr, cfg9[5] ? cfg9[5] : 1) != 0) return -8;

    uhci_hid_t *h = NULL;
    for (int i = 0; i < UHCI_MAX_HID; i++)
        if (!g_hid[i].used) { h = &g_hid[i]; break; }
    if (!h) return 0;

    h->used   = 1;
    h->kind   = kind;
    h->addr   = addr;
    h->iface  = iface;
    h->ep     = ep;
    h->maxp   = maxp;
    h->toggle = 0;

    usb_hid_set_protocol(addr, h->iface, 0);   /* 0 = boot protocol */
    uhci_arm_interrupt(h);
    g_u.hid_count++;
    return kind;
}

int WJZKernel_usb_init(void) {
    int rc = uhci_start();
    if (rc != 0) {
        WJZKernel_console_printf("[usb] UHCI 未就绪 (rc=%d)\n", rc);
        return rc;
    }

    int found = 0;
    for (int port = 1; port <= 2; port++) {
        uint16_t sc = uhci_portsc(port);
        WJZKernel_console_printf("[usb] 端口 %d: PORTSC=%x%s\n", port,
                                 (unsigned)sc, (sc & PORT_CCS) ? " (有设备)" : "");
        if (!(sc & PORT_CCS)) continue;

        /* addr 0 只能有一个设备, 所以一个一个来 */
        int k = uhci_enum_device(port, (uint8_t)(found + 1));
        if (k > 0) {
            found++;
            WJZKernel_console_printf("[usb] 端口 %d: %s 就绪\n", port,
                                     k == 1 ? "HID 键盘" : "HID 鼠标");
        } else if (k < 0) {
            WJZKernel_console_printf("[usb] 端口 %d: 枚举失败 (%d)\n", port, k);
        }
    }

    if (!found) {
        WJZKernel_console_puts("[usb] 没有找到 USB 输入设备 (只有 PS/2)\n");
        return -1;
    }
    return 0;
}
