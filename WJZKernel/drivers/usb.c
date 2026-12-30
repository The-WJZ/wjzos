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

/* USB 枚举的调试输出: settings.conf 里 boot_log=0 时整段静音 */
#define usb_logf(...) \
    do { if (WJZKernel_settings_boot("boot_log", 0)) WJZKernel_console_printf(__VA_ARGS__); } while (0)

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
    int      hci;           /* 1 = UHCI, 2 = EHCI */
    uint8_t  addr;
    uint8_t  ep;
    uint8_t  maxp;
    uint8_t  toggle;
    uint8_t  iface;
    uhci_td_t *td;          /* 常驻的中断 TD (UHCI) */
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

/* 当前在枚举的控制器: 1 = UHCI, 2 = EHCI。控制传输按它分派。 */
static int g_hci;
static uint8_t g_next_addr = 1;      /* 下一个要分配的 USB 地址 (1..127) */

/* 控制器要 DMA 的几块内存: 帧列表 / 控制队列头 / 控制 TD / 中断队列头 /
 * 传输缓冲。放在 BSS 里, 物理地址低, 保证控制器能读到。 */
static uint32_t   g_st_fl[1024] __attribute__((aligned(4096)));
static uhci_qh_t  g_st_cqh      __attribute__((aligned(16)));
static uhci_td_t  g_st_ctd[3]   __attribute__((aligned(16)));
static uhci_qh_t  g_st_iqh      __attribute__((aligned(16)));
static uint8_t    g_st_buf[4096] __attribute__((aligned(4096)));
static uhci_td_t  g_st_htd[UHCI_MAX_HID] __attribute__((aligned(16)));
static uhci_qh_t  g_st_hiqh[UHCI_MAX_HID] __attribute__((aligned(16)));
static uint8_t    g_st_hidrd[256] __attribute__((aligned(16)));

/* ── EHCI 寄存器 / 数据结构 ────────────────────────────────────────
 * q35 (UTM 用的机型) 有 3 个 UHCI + 1 个 EHCI, 但 usb-kbd / usb-tablet
 * 在 QEMU 里默认挂在 EHCI 上 (总线 usb-bus.0), 三个 UHCI 口全是空的。
 * 只认 UHCI 就会出现"能进系统但一个字也打不进去"。这里再补一条 EHCI。 */
#define E_CAPLEN    0x00
#define E_HCSPARAM  0x04
/* 下面的偏移都是**相对运行寄存器基址** (base + CAPLENGTH), 不是 BAR 绝对偏移:
 * USBCMD 就在运行区第一个字, 早先按 BAR+0x10 去读写, 打到的是保留区,
 * 表现为"写进去读回来一样、HCRESET 永远不完成"。 */
#define E_USBCMD    0x00
#define E_USBSTS    0x04
#define E_USBINTR   0x08
#define E_FRINDEX   0x0C
#define E_CTRLDSS   0x10
#define E_PERIODIC  0x14
#define E_ASYNC     0x18
#define E_CONFIG    0x40
#define E_PORTSC    0x44

#define E_CMD_RS     0x00000001u
#define E_CMD_HCRST  0x00000002u
#define E_CMD_PSE    0x00000010u
#define E_CMD_ASE    0x00000020u
#define E_CMD_IAAD   0x00000040u   /* 异步门铃: 写完 qTD 敲一下, 调度器才会重看列表 */
#define E_STS_HALT   0x00001000u

#define E_PORT_CCS   0x00000001u
#define E_PORT_CSC   0x00000002u
#define E_PORT_PE    0x00000004u
#define E_PORT_PEC   0x00000008u
#define E_PORT_PR    0x00000100u
#define E_PORT_PP    0x00001000u

/* qTD token: bit7 = Active, bit8..9 = PID(0 OUT/1 IN/2 SETUP),
 * bit10..11 = CERR, bit15 = IOC, bit16..30 = 剩余字节, bit31 = togg */
#define EQ_ACTIVE    0x00000080u
#define EQ_HALTED    0x00000040u
#define EQ_BUFERR    0x00000020u
#define EQ_BABBLE    0x00000010u
#define EQ_XACTERR   0x00000008u

#define EQ_PID(v)    ((uint32_t)(v) << 8)
#define EQ_BYTES(v)  ((uint32_t)(v) << 16)

/* 注意: 必须让 sizeof 正好是 32 / 64 字节。EHCI 的链接指针低 5 位是标志位,
 * 控制器用 addr & ~0x1f 取实际地址, 所以结构体自身必须按 32/64 字节对齐,
 * 且数组里每个元素也要落在对齐边界上 (packed 48 字节的 QH 排成数组时,
 * 第 2 个元素就在 +0x30, 被控制器当成 +0x20 去读, 直接判成非法链接并把
 * 控制器 reset 掉: 表现就是"第一笔控制传输成功, 之后全部超时")。 */
typedef struct __attribute__((packed, aligned(32))) {
    uint32_t next;        /* 下一个 qTD (32 字节对齐, 低 5 位 = 0) */
    uint32_t alt;         /* 备用 qTD; 1 = 终止 */
    uint32_t token;
    uint32_t buf[5];
} ehci_qtd_t;

typedef struct __attribute__((packed, aligned(64))) {
    uint32_t next;        /* 水平链接: bit0 T, bit2:1 类型 (1 = QH) */
    uint32_t epchar;      /* 设备地址 / 端点 / 速度 / 最大包 */
    uint32_t epcap;
    uint32_t cur_qtd;
    uint32_t next_qtd;
    uint32_t alt_qtd;
    uint32_t token;
    uint32_t buf[5];
} ehci_qh_t;

_Static_assert(sizeof(ehci_qtd_t) == 32, "EHCI qTD 必须是 32 字节");
_Static_assert(sizeof(ehci_qh_t)  == 64, "EHCI QH 必须是 64 字节");

static struct {
    int       present;
    uint32_t  base;       /* MMIO 基址 (CAPLENGTH 在这里) */
    uint32_t  op;         /* 运行寄存器基址 = base + CAPLENGTH */
    uint32_t  nports;
    uint32_t *fl;         /* 周期帧列表 (1024 项, 4K 对齐) */
    ehci_qh_t *cqh;       /* 控制队列头 (保留, 实际用轮换池) */
    ehci_qtd_t *cqtd;     /* 控制 qTD (3 个) */
    uint8_t   *sbuf;      /* setup 包缓冲 (整页) */
    uint8_t   *dbuf;      /* 数据缓冲 (整页) */
} g_e;

static uint32_t   g_e_fl[1024] __attribute__((aligned(4096)));
static uint32_t   g_fl_sig = 0xFFFFFFFFu;   /* 帧列表当前对应的设备集合 */
static ehci_qh_t  g_e_cqhs[4]   __attribute__((aligned(64)));   /* 控制 QH 轮换池 */
static ehci_qh_t  g_e_head     __attribute__((aligned(64)));   /* 异步列表头 */
static ehci_qtd_t g_e_cqts[4][3] __attribute__((aligned(32)));  /* qTD 轮换池 */
static uint8_t    g_e_sbuf[4096] __attribute__((aligned(4096)));
static uint8_t    g_e_dbuf[4096] __attribute__((aligned(4096)));
static ehci_qh_t  g_e_iqh[UHCI_MAX_HID]  __attribute__((aligned(64)));
static ehci_qtd_t g_e_iqtd[UHCI_MAX_HID] __attribute__((aligned(32)));
static uint8_t    g_e_ibuf[UHCI_MAX_HID][4096] __attribute__((aligned(4096)));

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

/* 控制器分派用的前置声明 (EHCI 在文件后段实现) */
static int  ehci_start(void);
static int  ehci_control(uint8_t addr, const uint8_t *setup,
                         void *data, int len, int in);
static int  ehci_poll_slot(int idx, uint8_t *out, int max);
static void ehci_arm_index(int idx);
static void ehci_enum_ports(int *found);
static int  usb_setup_device(uint8_t addr);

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

    usb_logf("[usb] UHCI %x:%x BAR%d=%x (%s) base=%x\n",
                             (unsigned)dev.vendor, (unsigned)dev.device,
                             bar_idx, (unsigned)dev.bar[bar_idx],
                             io ? "IO" : "MMIO", (unsigned)g_u.base);

    /* 复位控制器 */
    o16(g_u.base + U_USBCMD, CMD_HCRESET);
    uint64_t spin = 0;
    while (i16(g_u.base + U_USBCMD) & CMD_HCRESET) {
        if (++spin > 2000000ULL) {
            usb_logf("[usb] HCRESET 超时, USBCMD=%x USBSTS=%x\n",
                                     (unsigned)i16(g_u.base + U_USBCMD),
                                     (unsigned)i16(g_u.base + U_USBSTS));
            return -4;
        }
    }
    usb_logf("[usb] HCRESET 完成, USBSTS=%x PORTSC1=%x PORTSC2=%x\n",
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
            usb_logf("[usb] 控制器起不来, USBSTS=%x USBFRNUM=%x\n",
                                     (unsigned)i16(g_u.base + U_USBSTS),
                                     (unsigned)i16(g_u.base + U_FRNUM));
            return -6;
        }
    }

    g_u.present = 1;
    usb_logf("[usb] 控制器就绪, USBSTS=%x FLBASE=%x FRNUM=%x CMD=%x\n",
                             (unsigned)i16(g_u.base + U_USBSTS),
                             (unsigned)i32(g_u.base + U_FLBASE),
                             (unsigned)i16(g_u.base + U_FRNUM),
                             (unsigned)i16(g_u.base + U_USBCMD));
    WJZKernel_timer_sleep_ms(20);
    usb_logf("[usb] 20ms 后 FRNUM=%x USBSTS=%x\n",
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
        usb_logf("[usb] TD 超时: setup=%x data=%x status=%x\n",
                                 (unsigned)g_u.ctd[0].status,
                                 (unsigned)g_u.ctd[data_idx >= 0 ? data_idx : 0].status,
                                 (unsigned)g_u.ctd[st].status);

    uhci_fl_clear();
    g_u.cqh->element = 1;
    /* 控制传输结束会把帧列表清空, 把已启用的 UHCI HID 全部重新挂回去 */
    for (int i = 0; i < UHCI_MAX_HID; i++)
        if (g_hid[i].used && g_hid[i].hci == 1) { uhci_arm_interrupt(&g_hid[i]); break; }

    for (int i = 0; i < ntd; i++) {
        uint32_t sts = g_u.ctd[i].status;
        if (sts & (TD_STALLED | TD_DBERR | TD_BABBLE | TD_CRC)) {
            usb_logf("[usb] 控制传输错误: td%d status=%x\n",
                                     i, (unsigned)sts);
            rc = -2;
        }
    }

    if (rc == 0 && len > 0 && in && data)
        memcpy(data, dbuf, (size_t)len);
    return rc;
}

/* 控制传输统一入口: 按当前控制器分派 */
static int usb_ctl(uint8_t addr, const uint8_t *setup,
                   void *data, int len, int in) {
    if (g_hci == 2) return ehci_control(addr, setup, data, len, in);
    return uhci_control(addr, setup, data, len, in);
}

/* 标准请求 */
static int usb_get_descriptor(uint8_t addr, uint8_t type, uint8_t idx,
                              void *out, int len) {
    uint8_t setup[8] = { 0x80, 0x06,
                         (uint8_t)(idx), (uint8_t)type,
                         0, 0, (uint8_t)len, (uint8_t)(len >> 8) };
    return usb_ctl(addr, setup, out, len, 1);
}

/* 同样的请求, 但按"类请求"发 (bmRequestType=0xA1)。个别固件只认这种形式。 */
static int usb_get_descriptor_class(uint8_t addr, uint8_t type, uint8_t idx,
                                    uint8_t iface, void *out, int len) {
    uint8_t setup[8] = { 0xA1, 0x06,
                         (uint8_t)(idx), (uint8_t)type,
                         (uint8_t)iface, 0,
                         (uint8_t)len, (uint8_t)(len >> 8) };
    return usb_ctl(addr, setup, out, len, 1);
}
static int usb_get_descriptor_iface(uint8_t addr, uint8_t type, uint8_t idx,
                                    uint8_t iface, void *out, int len) {
    uint8_t setup[8] = { 0x81, 0x06,
                         (uint8_t)(idx), (uint8_t)type,
                         (uint8_t)iface, 0,
                         (uint8_t)len, (uint8_t)(len >> 8) };
    return usb_ctl(addr, setup, out, len, 1);
}

static int usb_set_address(uint8_t addr) {
    uint8_t setup[8] = { 0x00, 0x05, (uint8_t)addr, 0, 0, 0, 0, 0 };
    return usb_ctl(0, setup, NULL, 0, 0);
}

static int usb_set_config(uint8_t addr, uint8_t cfg) {
    uint8_t setup[8] = { 0x00, 0x09, (uint8_t)cfg, 0, 0, 0, 0, 0 };
    return usb_ctl(addr, setup, NULL, 0, 0);
}

static int usb_hid_set_protocol(uint8_t addr, uint8_t iface, uint8_t proto) {
    uint8_t setup[8] = { 0x21, 0x0B, (uint8_t)proto, 0,
                          (uint8_t)iface, 0, 0, 0 };
    return usb_ctl(addr, setup, NULL, 0, 0);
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
            int alt = cfg[i + 3];
            int cls = cfg[i + 5], proto = cfg[i + 7];
            /* HID 接口: class 3, 或者 class 0 (只在设备级声明了 HID)。
             * 注意 class 9 是 **Hub**, 不是 HID —— usb-tablet 接在集线器
             * 后面时, UHCI 根端口上看到的那个 25 字节配置就是集线器本身。 */
            if (alt == 0 && cls == 0x03) {
                iface = cfg[i + 2];
                proto_out = proto;
                /* proto 1 = 键盘, 2 = 鼠标; 0 = 没有 boot 协议
                 * (usb-tablet 这类绝对坐标设备就落在这里) */
                kind = (proto == 1) ? 1 : ((proto == 2) ? 2 : 0);
            } else if (alt == 0 && cls == 0x09 && cfg[i + 6] == 0) {
                /* Hub: bDeviceClass=9 + bInterfaceSubClass=0 */
                iface = cfg[i + 2];
                proto_out = proto;
                kind = 4;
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

    /* 有 HID 接口但没有 boot 协议 (数位板/触控) —— 也要把接口/端点带出去,
     * 后面要靠它们去读报告描述符, 判断是不是绝对坐标设备 */
    *out_iface = (uint8_t)(iface >= 0 ? iface : 0);
    *out_ep    = (uint8_t)(ep >= 0 ? ep : 0);
    *out_maxp  = (uint8_t)maxp;
    *out_proto = (uint8_t)proto_out;

    if (iface < 0 || ep < 0 || kind == 0) return 0;
    return kind;
}

/* ── HID 报告描述符解析 (只认绝对 X/Y) ───────────────────────────
 *
 * 为什么需要: QEMU/UTM 的 usb-tablet 是 proto=0 的设备, 走的是"报告协议",
 * 报告布局完全由设备自己用一个小型字节码描述 (Usage Page / Usage /
 * Logical Min-Max / Report Size / Count / Input ...)。boot 协议的 3 字节
 * 鼠标格式在这儿一行都不成立, 硬套会读到乱七八糟的坐标。
 *
 * 这里只解出三件事: 按键在哪几位、X 在哪几位、Y 在哪几位, 以及 X/Y 是不是
 * 绝对坐标 (Input item 的 bit2 = 1 才是相对增量)。绝对才要接管 —— 相对设备
 * 照旧走 usb-mouse 那套增量解码。
 */
typedef struct {
    int used;
    int btn_off, btn_n;
    int x_off, x_size, x_lmin, x_lmax;
    int y_off, y_size, y_lmin, y_lmax;
    int wheel_off, wheel_size, wheel_lmin, wheel_lmax;
    int report_id;
    int report_bytes;
} hid_abs_t;

static hid_abs_t g_abs[UHCI_MAX_HID];

static int hid_parse_report(const uint8_t *d, int len, hid_abs_t *out) {
    int usage_page = 0;
    int lmin = 0, lmax = 0;
    int rsize = 0, rcount = 0;
    int report_id = 0;
    int bitpos = 0;
    int usages[16];
    int nusage = 0;
    int umin = -1, umax = -1;               /* Usage Minimum / Maximum */

    memset(out, 0, sizeof(*out));

    for (int i = 0; i + 1 <= len; ) {
        int prefix = d[i];
        int bsize = prefix & 0x03;              /* 0/1/2/3 → 0/1/2/4 字节 */
        if (bsize == 3) bsize = 4;
        int btype = (prefix >> 2) & 0x03;       /* 0 主条目 1 全局 2 局部 */
        int btag  = (prefix >> 4) & 0x0F;

        if (i + 1 + bsize > len) break;

        /* 取无符号值 (逻辑最小/最大按有符号解, 见下) */
        uint32_t uval = 0;
        int32_t sval = 0;
        for (int k = 0; k < bsize; k++)
            uval |= (uint32_t)d[i + 1 + k] << (8 * k);
        if (bsize > 0) {
            sval = (int32_t)uval;
            if (bsize < 4 && (uval & (1u << (8 * bsize - 1))))
                sval = (int32_t)(uval | (~0u << (8 * bsize)));
        }

        if (btype == 1) {                        /* 全局 */
            switch (btag) {
            case 0: usage_page = (int)uval; break;
            case 1: lmin = (int)sval; break;
            case 2: lmax = (int)sval; break;
            case 7: rsize = (int)uval; break;
            case 8: report_id = (int)uval; break;
            case 9: rcount = (int)uval; break;
            default: break;
            }
        } else if (btype == 2) {                 /* 局部 */
            if (btag == 0 && nusage < 16) {
                int usage;
                if (bsize == 4) {
                    /* 扩展形式: 低 16 位是 usage, 高 16 位是 usage page */
                    usage_page = (int)(uval >> 16);
                    usage = (int)(uval & 0xFFFF);
                } else {
                    usage = (int)uval;
                }
                usages[nusage++] = usage;
            } else if (btag == 1) {
                umin = (int)uval;                /* Usage Minimum */
            } else if (btag == 2) {
                umax = (int)uval;                /* Usage Maximum */
            }
        } else {                                 /* 主条目 */
            if (btag == 8 /* Input */) {         /* 只有 Input 会占报告位 */
                int constant = (uval & 0x01) != 0;
                int relative = (uval & 0x04) != 0;
                int n = rcount > 0 ? rcount : 1;

                if (!constant) {
                    for (int k = 0; k < n; k++) {
                        int u;
                        if (k < nusage) u = usages[k];
                        else if (umin >= 0 && umin + k <= umax) u = umin + k;
                        else u = nusage ? usages[nusage - 1] : -1;
                        int off = bitpos + k * rsize;

                        if (usage_page == 1 || usage_page == 0x0D) {
                            if (u == 0x30 && !out->x_size) {
                                out->x_off = off; out->x_size = rsize;
                                out->x_lmin = lmin; out->x_lmax = lmax;
                                out->used |= relative ? 0 : 1;
                            } else if (u == 0x31 && !out->y_size) {
                                out->y_off = off; out->y_size = rsize;
                                out->y_lmin = lmin; out->y_lmax = lmax;
                                out->used |= relative ? 0 : 2;
                            } else if (u == 0x38 && !out->wheel_size &&
                                       usage_page == 1) {
                                /* 滚轮 (Generic Desktop Wheel): QEMU 11 的
                                 * usb-tablet 描述符带这个字段 (报告 6 字节,
                                 * 第 5 字节有符号); 没有就不算。 */
                                out->wheel_off = off; out->wheel_size = rsize;
                                out->wheel_lmin = lmin; out->wheel_lmax = lmax;
                            }
                        }
                        /* 按键: Button page 的 1..3 或 Digitizer 的 Tip Switch */
                        if (!out->btn_n &&
                            ((usage_page == 0x09 && u >= 1 && u <= 3) ||
                             (usage_page == 0x0D && u == 0x42))) {
                            out->btn_off = off;
                            out->btn_n = n > 8 ? 8 : n;
                        }
                    }
                }
                bitpos += rsize * n;
                nusage = 0;
                umin = -1;
                umax = -1;
            } else if (btag == 10 /* Collection */ || btag == 12 /* End Collection */) {
                nusage = 0;
            }
        }

        i += 1 + bsize;
    }

    out->report_id = report_id;
    if (report_id) {                             /* 带报告 ID 时首字节是 ID */
        out->btn_off += 8;
        out->x_off += 8;
        out->y_off += 8;
        if (out->wheel_size) out->wheel_off += 8;
    }
    /* 报告总字节数由描述符推出来, 比相信端点 wMaxPacketSize 可靠:
     * QEMU 的 usb-tablet 端点只报 2 字节, 但报告其实是 5 字节。 */
    out->report_bytes = (bitpos + 7) / 8 + (report_id ? 1 : 0);

    /* 只要绝对 X/Y 齐了就算可接管 (used 的两位都置上了) */
    if (out->used != 3 || !out->x_size || !out->y_size) {
        memset(out, 0, sizeof(*out));
        return 0;
    }
    return 1;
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

int WJZKernel_usb_hid_count(void) {
    int n = 0;
    for (int i = 0; i < UHCI_MAX_HID; i++) if (g_hid[i].used) n++;
    return n;
}
int WJZKernel_usb_hid_kind(int i) {
    if (i < 0 || i >= UHCI_MAX_HID) return 0;
    return g_hid[i].used ? g_hid[i].kind : 0;
}

/* 轮询一个 HID 设备; 有数据返回长度, 没数据返回 0, 出错 <0 */
int WJZKernel_usb_hid_poll(int idx, uint8_t *out, int max) {
    if (idx < 0 || idx >= UHCI_MAX_HID) return 0;
    uhci_hid_t *h = &g_hid[idx];
    if (!h->used) return 0;
    if (h->hci == 2) return ehci_poll_slot(idx, out, max);
    if (!g_u.present || !h->td) return 0;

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

/* ── EHCI ────────────────────────────────────────────────────────
 *
 * 只做高速设备 (EHCI 根口上的设备本来就是高速的), 控制传输 + 中断 IN。
 * 批量/等时/split 不做 —— 键盘和 usb-tablet 用不上。
 *
 * 调度: 控制 QH 挂在异步列表 (自环), 中断 QH 挂周期帧列表 (1024 项,
 * 每项都指向 QH 链, 这样硬件每个微帧都会去试一次, NAK 就留着下次再试)。
 */

static inline uint32_t er(uint32_t off) {
    return *(volatile uint32_t *)(uintptr_t)(g_e.op + off);
}
static inline void ew(uint32_t off, uint32_t v) {
    *(volatile uint32_t *)(uintptr_t)(g_e.op + off) = v;
    __asm__ volatile("mfence" ::: "memory");
}

typedef struct {
    int found;
    WJZKernel_pci_dev_t dev;
} ehci_pick_t;

static int ehci_probe_cb(WJZKernel_pci_dev_t *dev, void *ctx) {
    if (dev->class_code != 0x0C) return 0;
    uint8_t sub = WJZKernel_pci_read8(dev->bus, dev->dev, dev->func, 0x0A);
    if (sub != 0x03) return 0;
    uint8_t pi = WJZKernel_pci_read8(dev->bus, dev->dev, dev->func, 0x09);
    /* 顺手把 USB 控制器都打出来: UTM 里出问题时能直接看到在哪条控制器上 */
    usb_logf("[usb] PCI %x:%x class=0C/03 progIF=%x\n",
                             (unsigned)dev->vendor, (unsigned)dev->device, (unsigned)pi);
    ehci_pick_t *p = (ehci_pick_t *)ctx;
    if (pi == 0x20 && !p->found) {
        p->dev = *dev;
        p->found = 1;
    }
    return 0;
}

static int eh_wait_qtd(ehci_qtd_t *q, int ms) {
    /* 必须用 sleep 轮询, 不能纯自旋: 虚拟机的控制器是 QEMU 主循环里的
     * 异步任务 (BH), 卡在 pause 自旋里它没机会跑, qTD 永远 ACTIVE ——
     * 第一轮能成只是因为前面正好睡过一会儿, 之后每一轮都"超时"。 */
    uint64_t deadline = WJZKernel_timer_monotonic_ns() + (uint64_t)ms * 1000000ull;
    while (((volatile ehci_qtd_t *)q)->token & EQ_ACTIVE) {
        if (WJZKernel_timer_monotonic_ns() > deadline) return -1;
        WJZKernel_timer_sleep_ms(1);
    }
    return 0;
}

static int ehci_start(void) {
    ehci_pick_t pick;
    pick.found = 0;
    memset(&pick.dev, 0, sizeof(pick.dev));
    WJZKernel_pci_scan(ehci_probe_cb, &pick);
    if (!pick.found) return -2;

    WJZKernel_pci_enable(&pick.dev, 0, 1, 1);

    uint32_t base = 0;
    for (int i = 0; i < 6; i++) {
        uint32_t b = pick.dev.bar[i];
        if (b == 0 || b == 0xFFFFFFFFu || (b & 1u)) continue;
        base = b & ~0x0Fu;
        break;
    }
    if (!base) return -3;

    g_e.base = base;
    uint8_t caplen = *(volatile uint8_t *)(uintptr_t)base;
    g_e.op   = base + (uint32_t)caplen;
    uint32_t hcs = *(volatile uint32_t *)(uintptr_t)(base + E_HCSPARAM);
    g_e.nports = hcs & 0x0F;

    usb_logf("[usb] EHCI %x:%x MMIO=%x CAPLEN=%d 端口=%d\n",
                             (unsigned)pick.dev.vendor, (unsigned)pick.dev.device,
                             (unsigned)base, (int)caplen, (int)g_e.nports);

    /* 复位 */
    usb_logf("[usb] EHCI 复位前 USBCMD=%x USBSTS=%x\n", er(E_USBCMD), er(E_USBSTS));
    ew(E_USBCMD, 0);
    WJZKernel_timer_sleep_ms(2);
    ew(E_USBCMD, E_CMD_HCRST);
    int ok = 0;
    for (int i = 0; i < 50; i++) {
        if (!(er(E_USBCMD) & E_CMD_HCRST)) { ok = 1; break; }
        WJZKernel_timer_sleep_ms(2);
    }
    usb_logf("[usb] EHCI 复位后 USBCMD=%x USBSTS=%x (%s)\n",
                             er(E_USBCMD), er(E_USBSTS), ok ? "ok" : "超时");
    if (!ok) return -4;

    g_e.fl   = g_e_fl;
    g_e.cqh  = &g_e_cqhs[0];
    g_e.cqtd = g_e_cqts[0];
    g_e.sbuf = g_e_sbuf;
    g_e.dbuf = g_e_dbuf;

    memset(g_e.fl, 0, sizeof(g_e_fl));
    for (int i = 0; i < 1024; i++) g_e.fl[i] = 1;
    g_fl_sig = 0xFFFFFFFFu;          /* 迫使 ehci_fl_chain 重新挂链 */
    memset(g_e_cqhs, 0, sizeof(g_e_cqhs));
    memset(g_e.cqtd, 0, sizeof(ehci_qtd_t) * 3);

    /* 异步列表的“头” QH: 必须带 H 位 (reclamation 起点) 和 HALTED token,
     * 这是 EHCI 规范里固定要有的那一个; 真正干活的 QH 链在它后面。
     * 早先把控制 QH 自己当头用 (H = 0), 控制器直接把整条列表当空表,
     * qTD 一直 ACTIVE, 表现为"有设备但读不到描述符"。 */
    memset(&g_e_head, 0, sizeof(g_e_head));
    g_e_head.next     = phys(&g_e_head) | 0x2u;
    g_e_head.epchar   = (1u << 15) | (2u << 12);
    g_e_head.next_qtd = 1;
    g_e_head.alt_qtd  = 1;
    g_e_head.token    = EQ_HALTED;

    /* 控制 QH 挂在头后面, 头指回控制 QH (循环) */
    g_e.cqh->next     = phys(&g_e_head) | 0x2u;
    g_e.cqh->next_qtd = 1;
    g_e.cqh->alt_qtd  = 1;
    g_e_head.next     = phys(g_e.cqh) | 0x2u;

    ew(E_USBCMD, 0);
    ew(E_USBSTS, 0x3Fu);
    ew(E_USBINTR, 0);
    ew(E_FRINDEX, 0);
    ew(E_CTRLDSS, 0);
    ew(E_PERIODIC, phys(g_e.fl));
    ew(E_ASYNC, phys(&g_e_head));
    ew(E_CONFIG, 1);                       /* 所有端口归 EHCI */
    ew(E_USBCMD, E_CMD_RS | E_CMD_PSE | E_CMD_ASE);

    uint64_t spin = 0;
    while (er(E_USBSTS) & E_STS_HALT) {
        if (++spin > 2000000ULL) {
            usb_logf("[usb] EHCI 起不来, USBCMD=%x USBSTS=%x\n",
                                     er(E_USBCMD), er(E_USBSTS));
            return -6;
        }
        WJZKernel_timer_sleep_ms(1);
    }
    usb_logf("[usb] EHCI 就绪, USBCMD=%x USBSTS=%x\n", er(E_USBCMD), er(E_USBSTS));

    g_e.present = 1;
    return 0;
}

/* 控制传输: setup + 可选数据 + 状态, 全部走异步列表里的控制 QH */
static int ehci_control(uint8_t addr, const uint8_t *setup,
                        void *data, int len, int in) {
    if (!g_e.present) return -1;
    if (len > 4000) len = 4000;
    static int ctl_n;
    ctl_n++;
    usb_logf("[usb] EHCI ctl#%d addr=%d len=%d in=%d\n", ctl_n, (int)addr, len, in);

    memcpy(g_e.sbuf, setup, 8);

    /* QH 和 qTD 都轮换用 4 组: 控制器侧按 qTD 地址缓存队列状态, 老用同一个
     * 地址会被当成"这串已经跑完了", 第二轮起就不执行。 */
    static int cq_rot;
    int slot = cq_rot++ & 3;
    ehci_qtd_t *qs = g_e_cqts[slot];
    ehci_qh_t  *qh = &g_e_cqhs[slot];
    memset(qs, 0, sizeof(ehci_qtd_t) * 3);
    memset(qh, 0, sizeof(ehci_qh_t));

    ehci_qtd_t *q0 = &qs[0];
    ehci_qtd_t *q1 = &qs[1];
    ehci_qtd_t *q2 = &qs[2];

    /* setup 阶段: PID=2, DATA0 */
    q0->next   = phys(q1);
    q0->alt    = 1;
    q0->token  = EQ_ACTIVE | EQ_PID(2) | (3u << 10) | EQ_BYTES(8);
    q0->buf[0] = phys(g_e.sbuf);

    ehci_qtd_t *dat = NULL;
    ehci_qtd_t *st;
    if (len > 0) {
        memset(g_e.dbuf, 0, 4096);
        dat = q1;
        dat->next   = phys(q2);
        dat->alt    = 1;
        dat->token  = EQ_ACTIVE | EQ_PID(in ? 1 : 0) | (3u << 10) | (1u << 31) | EQ_BYTES((uint32_t)len);
        dat->buf[0] = phys(g_e.dbuf);
        st = q2;
    } else {
        st = q1;
    }

    /* 状态阶段: 方向反过来, 0 字节, DATA1 */
    st->next   = 1;
    st->alt    = 1;
    st->token  = EQ_ACTIVE | EQ_PID(in ? 0 : 1) | (3u << 10) | (1u << 31) | (1u << 15);
    st->buf[0] = phys(g_e.sbuf);

    qh->next     = phys(&g_e_head) | 0x2u;
    qh->epchar   = (uint32_t)addr | (0u << 8) | (2u << 12) | (64u << 16) | (8u << 28);
    qh->next_qtd = phys(q0);
    qh->alt_qtd  = 1;
    g_e_head.next = phys(qh) | 0x2u;
    __asm__ volatile("mfence" ::: "memory");

    /* 清掉挂起的中断位, 再敲异步门铃让控制器从列表头重新解析 */
    ew(E_USBSTS, er(E_USBSTS) & 0x3Fu);
    ew(E_USBCMD, (er(E_USBCMD) | E_CMD_RS | E_CMD_ASE | E_CMD_IAAD) & ~E_CMD_HCRST);
    for (int i = 0; i < 20; i++) {
        if (er(E_USBSTS) & 0x20u) break;          /* 等 IAA 应答 */
        WJZKernel_timer_sleep_ms(1);
    }
    ew(E_USBSTS, er(E_USBSTS) & 0x3Fu);

    int rc = 0;
    if (eh_wait_qtd(q0, 60) != 0) rc = -1;
    else if (dat && eh_wait_qtd(dat, 60) != 0) rc = -1;
    else if (eh_wait_qtd(st, 60) != 0) rc = -1;

    if (rc != 0)
        usb_logf("[usb] EHCI 传输超时: setup=%x data=%x st=%x qh(cur=%x next=%x tok=%x) sts=%x cmd=%x\n",
                                 q0->token, dat ? dat->token : 0, st->token,
                                 qh->cur_qtd, qh->next_qtd, qh->token,
                                 er(E_USBSTS), er(E_USBCMD));

    usb_logf("[usb] EHCI ctl#%d 结束: rc=%d q0=%x st=%x\n", ctl_n, rc, q0->token, st->token);

    for (int i = 0; i < 3; i++) {
        uint32_t tok = qs[i].token;
        if (tok & (EQ_HALTED | EQ_BUFERR | EQ_BABBLE | EQ_XACTERR)) {
            usb_logf("[usb] EHCI 传输错误: qtd%d token=%x\n", i, tok);
            rc = -2;
        }
    }

    if (rc == 0 && len > 0 && in && data) memcpy(data, g_e.dbuf, (size_t)len);
    return rc;
}

/* 中断 QH 链 → 周期帧列表 (每个微帧都试一次)
 * 只有"有哪些设备"变了才需要重写: 帧列表里的链接指向正在被控制器解析的
 * QH, 每轮轮询都全量重写会把 QH 的 next 字段短暂清掉, 控制器读到 0 这种
 * 非法链接就会 "processing error - resetting ehci HC", 表现是整个输入
 * 突然卡死。 */
static void ehci_fl_chain(void) {
    uint32_t sig = 0;
    for (int i = 0; i < UHCI_MAX_HID; i++)
        if (g_hid[i].used && g_hid[i].hci == 2) sig |= 1u << i;
    if (sig == g_fl_sig) return;
    g_fl_sig = sig;

    ehci_qh_t *head = NULL;
    for (int i = UHCI_MAX_HID - 1; i >= 0; i--) {
        if (!g_hid[i].used || g_hid[i].hci != 2) continue;
        ehci_qh_t *q = &g_e_iqh[i];
        q->next = head ? (phys(head) | 0x2u) : 1u;
        head = q;
    }
    for (int i = 0; i < 1024; i++)
        g_e.fl[i] = head ? (phys(head) | 0x2u) : 1u;
    __asm__ volatile("mfence" ::: "memory");
}

static void ehci_arm_index(int idx) {
    if (idx < 0 || idx >= UHCI_MAX_HID) return;
    uhci_hid_t *h = &g_hid[idx];
    if (!h->used || h->hci != 2) return;

    ehci_qtd_t *q = &g_e_iqtd[idx];
    ehci_qh_t *qh = &g_e_iqh[idx];

    /* 1) 先填 qTD, token 最后写 ACTIVE; 其余字段各写一次 */
    q->next = 1;
    q->alt  = 1;
    q->buf[0] = phys(g_e_ibuf[idx]);
    for (int i = 1; i < 5; i++) q->buf[i] = 0;
    __asm__ volatile("mfence" ::: "memory");
    q->token = EQ_ACTIVE | EQ_PID(1) | (3u << 10) | ((uint32_t)h->toggle << 31) |
               EQ_BYTES(h->maxp);

    /* 2) QH 的静态字段只在第一次挂上时初始化, 之后绝不 memset —— 
     * 控制器随时可能读它, 清成 0 就是非法链接, 会被 reset */
    if (!qh->epchar) {
        qh->next    = 1;
        qh->epcap   = 0;
        qh->cur_qtd = 0;
        qh->next_qtd = 1;
        qh->alt_qtd = 1;
        qh->token   = 0;
        qh->epchar  = (uint32_t)h->addr | ((uint32_t)h->ep << 8) |
                      (2u << 12) | ((uint32_t)h->maxp << 16);
        __asm__ volatile("mfence" ::: "memory");
    }

    /* 3) 只更新 overlay 的 "下一 qTD" 指针: 单次 32 位写, 控制器要么读
     * 到旧的终止符 (这一帧先跳过), 要么读到新的 qTD, 不会看到半截状态 */
    qh->cur_qtd  = 0;
    qh->token    = 0;
    __asm__ volatile("mfence" ::: "memory");
    qh->next_qtd = phys(q);
    __asm__ volatile("mfence" ::: "memory");

    ehci_fl_chain();
}

/* 控制器被固件/QEMU 复位过 (USBSTS.HALT 又起来了) 时把它拉回来:
 * 重新给寄存器写一遍基址再启动, 并重挂所有中断 QH。 */
static void ehci_kick(void) {
    if (!g_e.present) return;
    if (!(er(E_USBSTS) & E_STS_HALT)) return;

    usb_logf("[usb] EHCI 处于停机状态, 重新启动控制器 (USBCMD=%x)\n", er(E_USBCMD));
    ew(E_USBCMD, 0);
    ew(E_USBSTS, 0x3Fu);
    ew(E_ASYNC, phys(&g_e_head));
    ew(E_PERIODIC, phys(g_e.fl));
    ew(E_CONFIG, 1);
    ew(E_USBCMD, E_CMD_RS | E_CMD_PSE | E_CMD_ASE);
    g_fl_sig = 0xFFFFFFFFu;
    for (int i = 0; i < UHCI_MAX_HID; i++)
        if (g_hid[i].used && g_hid[i].hci == 2) ehci_arm_index(i);
}

static int ehci_poll_slot(int idx, uint8_t *out, int max) {
    if (idx < 0 || idx >= UHCI_MAX_HID || !g_e.present) return 0;
    ehci_kick();
    uhci_hid_t *h = &g_hid[idx];
    ehci_qtd_t *q = &g_e_iqtd[idx];
    uint32_t tok = ((volatile ehci_qtd_t *)q)->token;

    if (tok & EQ_ACTIVE) return 0;                /* 还在传 (含 NAK) */

    if (tok & (EQ_HALTED | EQ_BUFERR | EQ_BABBLE | EQ_XACTERR)) {
        ehci_arm_index(idx);
        return -1;
    }

    uint32_t remain = (tok >> 16) & 0x7FFFu;
    if (remain > h->maxp) remain = h->maxp;   /* 控制器异常回报时避免 len 为负、一直读不到数据 */
    int len = (int)h->maxp - (int)remain;
    if (len < 0) len = 0;
    if (len > max) len = max;
    if (len > 0) memcpy(out, g_e_ibuf[idx], (size_t)len);

    memset(g_e_ibuf[idx], 0, 4096);
    h->toggle ^= 1;
    ehci_arm_index(idx);
    return len;
}

static int ehci_port_reset(int port) {
    uint32_t off = E_PORTSC + (uint32_t)(port - 1) * 4u;
    uint32_t sc  = er(off);
    if (!(sc & E_PORT_CCS)) return -1;

    if (sc & E_PORT_CSC) ew(off, E_PORT_CSC);
    ew(off, (sc & E_PORT_PP) | E_PORT_PR);
    uint64_t spins = 0;
    while (er(off) & E_PORT_PR) {
        if (++spins > 120ULL) break;      /* 最多等 ~120ms, 用睡而不是自旋 */
        WJZKernel_timer_sleep_ms(1);
    }
    WJZKernel_timer_sleep_ms(10);

    ew(off, (sc & E_PORT_PP) | E_PORT_PE);    /* PE 是写 1 置位 */
    WJZKernel_timer_sleep_ms(10);

    sc = er(off);
    if (sc & E_PORT_CSC) ew(off, E_PORT_CSC);
    if (sc & E_PORT_PEC) ew(off, E_PORT_PEC);
    return (sc & E_PORT_PE) ? 0 : -2;
}

static void ehci_enum_ports(int *found) {
    if (!g_e.present) return;
    g_hci = 2;
    for (int p = 1; p <= (int)g_e.nports; p++) {
        uint32_t sc = er(E_PORTSC + (uint32_t)(p - 1) * 4u);
        usb_logf("[usb] EHCI 端口 %d: PORTSC=%x%s\n", p, sc,
                                 (sc & E_PORT_CCS) ? " (有设备)" : "");
        if (!(sc & E_PORT_CCS)) continue;

        /* 端口复位/枚举最多试 3 次: UTM 里虚拟机慢, 第一次复位后设备
         * 经常还没把 enable 位置起来, 一次失败就把键盘整条跳过了。 */
        int rc = -1, k = 0;
        for (int attempt = 0; attempt < 3 && k <= 0; attempt++) {
            rc = ehci_port_reset(p);
            usb_logf("[usb] EHCI 端口 %d 复位(第 %d 次): rc=%d PORTSC=%x\n",
                                     p, attempt + 1, rc,
                                     er(E_PORTSC + (uint32_t)(p - 1) * 4u));
            if (rc != 0) { WJZKernel_timer_sleep_ms(30); continue; }
            k = usb_setup_device(g_next_addr++);
            if (k <= 0) {
                usb_logf("[usb] EHCI 端口 %d 枚举返回 %d, 重试\n", p, k);
                WJZKernel_timer_sleep_ms(30);
            }
        }
        if (k > 0) {
            (*found)++;
            usb_logf("[usb] EHCI 端口 %d: %s 就绪\n", p,
                                     k == 1 ? "HID 键盘" :
                                     k == 2 ? "HID 鼠标" :
                                     k == 4 ? "USB 集线器 (下游已展开)" :
                                              "HID 绝对指针 (数位板/触控)");
        } else if (k < 0) {
            usb_logf("[usb] EHCI 端口 %d: 枚举失败 (%d)\n", p, k);
        }
    }
}

/* ── 初始化 + 枚举 ────────────────────────────────────────────── */

static int usb_setup_device(uint8_t addr);
static int usb_hub_open(uint8_t addr);

/* 设备已在地址 addr 上就绪 (SET_ADDRESS 已完成): 读描述符、认类型、注册 */
static int usb_setup_device(uint8_t addr) {
    uint8_t iface = 0, ep = 0, maxp = 0;

    uint8_t dev8[8];
    memset(dev8, 0, sizeof(dev8));
    if (usb_get_descriptor(0, 1, 0, dev8, 8) != 0) {
        WJZKernel_console_puts("[usb] 读设备描述符(8) 失败\n");
        return -2;
    }
    usb_logf("[usb] dev8: %x.%x class=%x/%x ep0=%x\n",
                             (unsigned)dev8[0], (unsigned)dev8[1],
                             (unsigned)dev8[4], (unsigned)dev8[5],
                             (unsigned)dev8[7]);

    /* 3 = 低 8 位, 5.. 是类; 这里只看是不是 HID (0x03) */
    /* devcls: 0x00 = 每接口自己声明, 0x09 = 设备级 HID (键鼠都是这种) */
    uint8_t devcls = dev8[4];
    if (devcls != 0x00 && devcls != 0x09) return -3;   /* 集线器等先跳过 */

    if (usb_set_address(addr) != 0) {
        usb_logf("[usb] SET_ADDRESS(%d) 失败\n", addr);
        return -4;
    }
    WJZKernel_timer_sleep_ms(10);

    uint8_t dev18[18];
    memset(dev18, 0, sizeof(dev18));
    if (usb_get_descriptor(addr, 1, 0, dev18, 18) != 0) {
        WJZKernel_console_puts("[usb] 读设备描述符(18) 失败\n");
        return -5;
    }

    uint8_t cfg9[9];
    memset(cfg9, 0, sizeof(cfg9));
    if (usb_get_descriptor(addr, 2, 0, cfg9, 9) != 0) {
        WJZKernel_console_puts("[usb] 读配置描述符(9) 失败\n");
        return -6;
    }

    int total = cfg9[2] | (cfg9[3] << 8);
    if (total <= 9 || total > 1024) total = 64;

    uint8_t *cfg = g_u.buf + 2048;
    memset(cfg, 0, 1024);
    if (usb_get_descriptor(addr, 2, 0, cfg, total) != 0) {
        WJZKernel_console_puts("[usb] 读配置描述符(全部) 失败\n");
        return -7;
    }

    uint8_t proto = 0;
    int kind = uhci_parse_config(cfg, total, &iface, &ep, &maxp, &proto);
    usb_logf("[usb] 配置 %d 字节: iface=%d ep=%d maxp=%d proto=%d kind=%d\n",
                             total, (int)iface, (int)ep, (int)maxp, (int)proto, kind);
    {   /* 描述符逐条打印: 解析对不上时能一眼看出是类/协议/端点哪里不同 */
        int i = 0;
        while (i + 2 <= total) {
            int blen = cfg[i];
            if (blen <= 0) break;
            usb_logf("[usb]   desc@%d len=%d type=%x\n",
                                     i, blen, (unsigned)cfg[i + 1]);
            i += blen;
        }
        if (WJZKernel_settings_boot("boot_log", 0)) {
            usb_logf("[usb] cfg 原始:");
            for (int i = 0; i < total && i < 64; i++)
                WJZKernel_console_printf(" %x", (unsigned)cfg[i]);
            WJZKernel_console_puts("\n");
        }
    }

    hid_abs_t abs_layout;
    memset(&abs_layout, 0, sizeof(abs_layout));
    int configured = 0;

    if (kind == 0 && ep > 0) {
        /* 没有 boot 协议: 十有八九是 UTM/QEMU 的 usb-tablet 或触控屏。
         * 它走报告协议, 报告布局写在 HID 报告描述符里 —— 读出来看 X/Y
         * 是不是绝对坐标, 是就当成"绝对指针"接管, 否则照旧跳过。
         *
         * 顺序很关键: 先把设备 SET_CONFIGURATION 生效再读描述符。没配置
         * 之前不少设备 (QEMU 的 usb-tablet 就是) 对 GET_DESCRIPTOR(0x22)
         * 直接回 STALL —— 第一次试的时候就是栽在这儿。 */
        if (usb_set_config(addr, cfg9[5] ? cfg9[5] : 1) != 0) {
            WJZKernel_console_puts("[usb] 读描述符前 SET_CONFIGURATION 失败\n");
            return -8;
        }
        configured = 1;

        int hid_len_off = -1;
        int rdlen = 256;
        for (int i = 0; i + 9 <= total; ) {
            int blen = cfg[i];
            if (blen <= 0) break;
            if (cfg[i + 1] == 0x21 && blen >= 9 &&
                (cfg[i + 6] >= 1) && cfg[i + 7] == 0x22) {
                hid_len_off = i + 8;
                break;
            }
            i += blen;
        }
        if (hid_len_off >= 0 && hid_len_off + 1 < total) {
            int n = cfg[hid_len_off] | (cfg[hid_len_off + 1] << 8);
            if (n > 0 && n <= 256) rdlen = n;
        }
        /* 有些设备 (QEMU 的 usb-tablet 就是) 配置里不带 0x21 描述符,
         * 那就直接要 256 字节 —— 设备只会回它真实的长度, 多要无害。 */

        uint8_t *rd = g_st_hidrd;             /* 报告描述符读进独立缓冲 */
        memset(rd, 0, 256);

        int read_ok = (usb_get_descriptor_iface(addr, 0x22, 0, iface, rd, rdlen) == 0);
        if (!read_ok) {
            /* class 请求也试一次: 有些固件只认 bmRequestType=0xA1 的形式 */
            read_ok = (usb_get_descriptor_class(addr, 0x22, 0, iface, rd, rdlen) == 0);
            if (read_ok) WJZKernel_console_puts("[usb] 标准请求被拒, 类请求拿到了报告描述符\n");
        }

        int ok = 0;
        if (read_ok) {
            ok = hid_parse_report(rd, rdlen, &abs_layout);
            usb_logf("[usb] 报告描述符 %d 字节: %s (btn@%d/%d X@%d/%d %d..%d Y@%d/%d %d..%d)\n",
                                     rdlen,
                                     ok ? "绝对坐标" : "不是绝对坐标",
                                     abs_layout.btn_off, abs_layout.btn_n,
                                     abs_layout.x_off, abs_layout.x_size,
                                     abs_layout.x_lmin, abs_layout.x_lmax,
                                     abs_layout.y_off, abs_layout.y_size,
                                     abs_layout.y_lmin, abs_layout.y_lmax);
            usb_logf("[usb] 报告描述符原文: %x %x %x %x %x %x %x %x ...\n",
                                     (unsigned)rd[0], (unsigned)rd[1],
                                     (unsigned)rd[2], (unsigned)rd[3],
                                     (unsigned)rd[4], (unsigned)rd[5],
                                     (unsigned)rd[6], (unsigned)rd[7]);
        }

        if (!ok) {
            /* 兜底: QEMU/UTM 的 usb-tablet 不认 GET_DESCRIPTOR(0x22) 时
             * (会回 STALL), 只能按它的固定报告布局接管:
             *   byte0      按键 bit0..2
             *   byte1..2   X 16 位小端, 绝对, 逻辑 0..32767
             *   byte3..4   Y 16 位小端, 绝对
             * 这是"知道自己在跟谁说话"的兜底, 不是瞎猜: 接口 class=9/0、
             * proto=0、只有一个中断 IN 端点, 正是这个设备的样子。 */
            if (devcls == 0x09 && proto == 0 && ep > 0) {
                memset(&abs_layout, 0, sizeof(abs_layout));
                abs_layout.used = 3;
                abs_layout.btn_off = 0;  abs_layout.btn_n = 3;
                abs_layout.x_off = 8;    abs_layout.x_size = 16;
                abs_layout.x_lmin = 0;   abs_layout.x_lmax = 32767;
                abs_layout.y_off = 24;   abs_layout.y_size = 16;
                abs_layout.y_lmin = 0;   abs_layout.y_lmax = 32767;
                abs_layout.report_bytes = 5;
                ok = 1;
                WJZKernel_console_puts("[usb] 报告描述符读不到, 按 QEMU usb-tablet 固定布局 (5 字节: 键/X16/Y16 绝对) 接管\n");
            }
        }
        if (!ok) {
            WJZKernel_console_puts("[usb] 报告描述符读不到, 也认不出布局, 跳过该设备\n");
            return 0;
        }
        if (abs_layout.report_bytes > 0 && abs_layout.report_bytes > maxp)
            maxp = abs_layout.report_bytes;
        kind = 3;                             /* 绝对指针 (数位板/触控) */
    }

    if (kind == 0) {
        usb_logf("[usb] 跳过 addr %d: 不是键盘/鼠标/绝对指针\n", addr);
        return 0;
    }

    if (!configured && usb_set_config(addr, cfg9[5] ? cfg9[5] : 1) != 0) {
        WJZKernel_console_puts("[usb] SET_CONFIGURATION 失败\n");
        return -8;
    }

    if (kind == 4) {                     /* Hub: 自己没报告, 去展开下游端口 */
        return usb_hub_open(addr) >= 0 ? 4 : 0;
    }

    uhci_hid_t *h = NULL;
    for (int i = 0; i < UHCI_MAX_HID; i++)
        if (!g_hid[i].used) { h = &g_hid[i]; break; }
    if (!h) return 0;

    h->used   = 1;
    h->kind   = kind;
    h->hci    = g_hci;
    h->addr   = addr;
    h->iface  = iface;
    h->ep     = ep;
    h->maxp   = maxp;
    h->toggle = 0;

    int slot = (int)(h - g_hid);
    if (kind == 3) {
        /* 绝对指针: 报告布局记到槽位上, 由 input.c 按位偏移解码。
         * 千万不能给它 SET_PROTOCOL(0) —— 非 boot 设备对这条请求直接
         * STALL, 端点就废了。 */
        g_abs[slot] = abs_layout;
        usb_logf("[usb] 槽 %d: 绝对指针, 报告 %d 字节, 逻辑 %d..%d / %d..%d\n",
                                 slot, maxp,
                                 abs_layout.x_lmin, abs_layout.x_lmax,
                                 abs_layout.y_lmin, abs_layout.y_lmax);
    } else {
        usb_hid_set_protocol(addr, h->iface, 0);   /* 0 = boot protocol */
    }
    if (h->hci == 2) ehci_arm_index(slot);
    else             uhci_arm_interrupt(h);
    return kind;
}

/* ── USB Hub (只做"展开子设备"这一件事) ──────────────────────────
 *
 * 为什么必须有: QEMU/UTM 把键盘和 usb-tablet 一起挂上来时, 根端口不够
 * 就会自动插一个集线器, 触控设备躲在 hub 后面。不认 hub, 根端口上看到
 * 的就是那个 25 字节的 Hub 配置 (class 9 / maxp 2), 现象是"触控完全
 * 不动"。这里只做启动期的一轮: 上电 → 复位端口 → 枚举子设备。
 * (Hub 的中断状态端点不轮询: 触摸设备开机就在, 不需要热插拔。)
 */
#define HUB_SET_FEATURE   0x03
#define HUB_CLEAR_FEATURE 0x01
#define HUB_GET_STATUS    0x00
#define HUB_PORT_POWER    8
#define HUB_PORT_RESET    4
#define HUB_C_PORT_RESET  20

static int hub_req(uint8_t addr, uint8_t bm, uint8_t req, uint16_t val,
                   uint8_t port, void *data, int len, int in) {
    uint8_t setup[8] = { bm, req,
                         (uint8_t)val, (uint8_t)(val >> 8),
                         (uint8_t)port, 0,
                         (uint8_t)len, (uint8_t)(len >> 8) };
    return usb_ctl(addr, setup, data, len, in);
}

static int hub_port_status(uint8_t addr, uint8_t port, uint16_t *status,
                           uint16_t *change) {
    uint8_t d[4];
    memset(d, 0, sizeof(d));
    if (hub_req(addr, 0xA3, HUB_GET_STATUS, 0, port, d, 4, 1) != 0) return -1;
    if (status) *status = (uint16_t)(d[0] | (d[1] << 8));
    if (change) *change = (uint16_t)(d[2] | (d[3] << 8));
    return 0;
}

static int usb_hub_open(uint8_t addr) {
    /* hub 描述符 (GET_DESCRIPTOR 0x29) 有的实现直接 STALL, 读不到就按
     * QEMU/Linux 的习惯按 8 个端口去探测 —— GET_STATUS 本身也是探测,
     * 空端口只会返回 0, 不会出错。 */
    uint8_t hd[8];
    int nports = 8;
    memset(hd, 0, sizeof(hd));
    int drc = hub_req(addr, 0xA0, 0x06, 0x2900, 0, hd, 8, 1);
    if (drc == 0 && hd[2] >= 1 && hd[2] <= 8) {
        nports = hd[2];
        usb_logf("[usb] hub @%d: %d 个下游端口\n", addr, nports);
    } else {
        usb_logf("[usb] hub @%d: 无 hub 描述符 (rc=%d), 按 %d 口探测\n",
                                 addr, drc, nports);
    }

    for (int p = 1; p <= nports; p++) {
        hub_req(addr, 0x23, HUB_SET_FEATURE, HUB_PORT_POWER, (uint8_t)p, NULL, 0, 0);
    }
    WJZKernel_timer_sleep_ms(80);

    int found = 0;
    for (int p = 1; p <= nports; p++) {
        uint16_t st = 0, ch = 0;
        if (hub_port_status(addr, (uint8_t)p, &st, &ch) != 0) {
            if (p <= 2) usb_logf("[usb] hub 端口 %d: GET_STATUS 失败\n", p);
            continue;
        }
        if (!(st & 0x0001)) continue;              /* 没插东西 */

        usb_logf("[usb] hub 端口 %d: status=%x, 复位中\n",
                                 p, (unsigned)st);
        hub_req(addr, 0x23, HUB_SET_FEATURE, HUB_PORT_RESET, (uint8_t)p, NULL, 0, 0);
        WJZKernel_timer_sleep_ms(120);

        for (int i = 0; i < 6; i++) {
            if (hub_port_status(addr, (uint8_t)p, &st, &ch) != 0) break;
            if (st & 0x0002) break;                /* 已使能 (enable) */
            WJZKernel_timer_sleep_ms(20);
        }
        /* 清掉复位变化位, 再撤 PORT_RESET */
        hub_req(addr, 0x23, HUB_SET_FEATURE, HUB_C_PORT_RESET, (uint8_t)p, NULL, 0, 0);
        hub_req(addr, 0x23, HUB_CLEAR_FEATURE, HUB_PORT_RESET, (uint8_t)p, NULL, 0, 0);

        if (!(st & 0x0002)) {
            usb_logf("[usb] hub 端口 %d 复位后未使能 (status=%x)\n",
                                     p, (unsigned)st);
            continue;
        }

        uint8_t child = g_next_addr++;
        int k = usb_setup_device(child);
        usb_logf("[usb] hub 端口 %d -> addr %d: %s\n", p, (int)child,
                                 k > 0 ? "就绪" : (k == 0 ? "跳过" : "失败"));
        if (k > 0) found++;
    }

    return found;
}

/* 根端口: 复位 → 分配地址 → 交给 usb_setup_device */
static int uhci_enum_device(int port) {
    int rst = uhci_port_reset(port);
    usb_logf("[usb] 端口 %d 复位: rc=%d PORTSC=%x\n",
                             port, rst, (unsigned)uhci_portsc(port));
    if (rst != 0) return -1;
    return usb_setup_device(g_next_addr++);
}

int WJZKernel_usb_hid_abs(int idx, WJZKernel_hid_abs_t *out) {
    if (idx < 0 || idx >= UHCI_MAX_HID || !g_abs[idx].used) return 0;
    if (out) {
        out->btn_off = g_abs[idx].btn_off;
        out->btn_n   = g_abs[idx].btn_n;
        out->x_off   = g_abs[idx].x_off;
        out->x_size  = g_abs[idx].x_size;
        out->x_lmin  = g_abs[idx].x_lmin;
        out->x_lmax  = g_abs[idx].x_lmax;
        out->y_off   = g_abs[idx].y_off;
        out->y_size  = g_abs[idx].y_size;
        out->y_lmin  = g_abs[idx].y_lmin;
        out->y_lmax  = g_abs[idx].y_lmax;
        out->wheel_off  = g_abs[idx].wheel_off;
        out->wheel_size = g_abs[idx].wheel_size;
        out->wheel_lmin = g_abs[idx].wheel_lmin;
        out->wheel_lmax = g_abs[idx].wheel_lmax;
        out->report_id = g_abs[idx].report_id;
    }
    return 1;
}

int WJZKernel_usb_init(void) {
    int found = 0;

    /* 1) UHCI (老机型: i440fx / PIIX3, QEMU 的默认 pc 机型) */
    if (uhci_start() == 0) {
        g_hci = 1;
        for (int port = 1; port <= 2; port++) {
            uint16_t sc = uhci_portsc(port);
            usb_logf("[usb] 端口 %d: PORTSC=%x%s\n", port,
                                     (unsigned)sc, (sc & PORT_CCS) ? " (有设备)" : "");
            if (!(sc & PORT_CCS)) continue;

            /* addr 0 只能有一个设备, 所以一个一个来; 地址由 g_next_addr 统一分配 */
            int k = uhci_enum_device(port);
            if (k > 0) {
                found++;
                usb_logf("[usb] 端口 %d: %s 就绪\n", port,
                                         k == 1 ? "HID 键盘" :
                                         k == 2 ? "HID 鼠标" :
                                         k == 4 ? "USB 集线器 (下游已展开)" :
                                                  "HID 绝对指针 (数位板/触控)");
            } else if (k < 0) {
                usb_logf("[usb] 端口 %d: 枚举失败 (%d)\n", port, k);
            }
        }
    } else {
        usb_logf("[usb] UHCI 未就绪\n");
    }

    /* 2) EHCI (q35 / UTM: 键盘和数位板挂在这条控制器上, UHCI 三个口全是空的) */
    if (ehci_start() == 0) {
        ehci_enum_ports(&found);
    }

    if (!found) {
        WJZKernel_console_puts("[usb] 没有找到 USB 输入设备 (只有 PS/2)\n");
        return -1;
    }
    return 0;
}
