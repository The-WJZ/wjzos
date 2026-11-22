/*
 * drivers/net.c — 网卡驱动 (多驱动 + 全总线扫描)
 *
 * 以前这里有两个硬伤, 真机插网线必然不通:
 *   1. 只扫 PCI bus 0, 而真机的网卡经常挂在 PCIe 根端口后面 (bus 1/2),
 *      于是 pci_find() 直接返回 -1, 内核报"没有可用网卡"。
 *   2. 只认 Intel 82540EM (8086:100E, 也就是 QEMU 的 e1000)。真机上
 *      最常见的是 Realtek RTL8111/8168 系列和 Intel 的 I219 系列,
 *      一个都不认, 就算认出来也是 -2。
 *
 * 现在改成驱动表: 先把所有 class=02/00 的设备收集起来, 再逐个让驱动
 * probe。认不出来的设备会把 vendor:device 打出来, 方便对照着补驱动。
 *
 * 收发一律轮询 (不开网卡中断): 协议栈是同步等待的, 轮询简单可靠,
 * 也避开了和 PIC/IOAPIC 打交道的麻烦。
 */

#include "WJZKernel.h"
#include "pci.h"
#include "net.h"
#include <stdint.h>
#include <string.h>

/* ═══════════════════════════════════════════════════════════════
 *  驱动接口
 * ═══════════════════════════════════════════════════════════════ */

typedef struct nic_driver {
    const char *name;
    int  (*probe)(WJZKernel_pci_dev_t *dev);
    int  (*init)(WJZKernel_pci_dev_t *dev);
    int  (*send)(const void *frame, int len);
    void (*poll)(void);
} nic_driver_t;

static const nic_driver_t *g_drv;
static uint8_t  g_mac[6];
static char     g_name[24];
static char     g_mac_str[18];
static char     g_diag[128];
static int      g_ready;
static int      g_link;

static void mac_to_str(const uint8_t *m, char *out) {
    static const char hex[] = "0123456789abcdef";
    int n = 0;
    for (int i = 0; i < 6; i++) {
        if (i) out[n++] = ':';
        out[n++] = hex[m[i] >> 4];
        out[n++] = hex[m[i] & 15];
    }
    out[n] = 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  Intel 8254x / 82574 (e1000)
 *
 *  覆盖 QEMU 的 e1000 (8086:100E) 及其常见同族型号。
 *  I219/I225 (8086:15xx) 是 e1000e 家族, 寄存器和 PHY 初始化都不一样,
 *  不在本驱动范围内 —— 会打印型号让人知道要补驱动。
 * ═══════════════════════════════════════════════════════════════ */

#define E1000_CTRL   0x0000
#define E1000_STATUS 0x0008
#define E1000_EERD   0x0014
#define E1000_ICR    0x00C0
#define E1000_IMS    0x00D0
#define E1000_RCTL   0x0100
#define E1000_TCTL   0x0400
#define E1000_TIPG   0x0410
#define E1000_RDBAL  0x2800
#define E1000_RDBAH  0x2804
#define E1000_RDLEN  0x2808
#define E1000_RDH    0x2810
#define E1000_RDT    0x2818
#define E1000_TDBAL  0x3800
#define E1000_TDBAH  0x3804
#define E1000_TDLEN  0x3808
#define E1000_TDH    0x3810
#define E1000_TDT    0x3818
#define E1000_MTA    0x5200
#define E1000_RAL    0x5400
#define E1000_RAH    0x5404

#define CTRL_RST     0x04000000u
#define RCTL_EN      0x00000002u
#define RCTL_UPE     0x00000008u
#define RCTL_MPE     0x00000010u
#define RCTL_BAM     0x00008000u
#define RCTL_SECRC   0x04000000u
#define TCTL_EN      0x00000002u
#define TCTL_PSP     0x00000008u
#define TCTL_CT      0x00000100u
#define TCTL_COLD    0x00040000u

#define E1000_RX_DESC 32
#define E1000_TX_DESC 8

typedef struct __attribute__((packed)) {
    uint64_t addr;
    uint16_t length;
    uint16_t csum;
    uint8_t  status;
    uint8_t  errors;
    uint16_t special;
} e1000_rx_desc_t;

typedef struct __attribute__((packed)) {
    uint64_t addr;
    uint16_t length;
    uint8_t  cso;
    uint8_t  cmd;
    uint8_t  status;
    uint8_t  css;
    uint16_t special;
} e1000_tx_desc_t;

static volatile uint32_t *e_regs;
static e1000_rx_desc_t   *e_rx_ring;
static uint8_t           *e_rx_buf[E1000_RX_DESC];
static int                e_rx_idx;
static e1000_tx_desc_t   *e_tx_ring;
static uint8_t           *e_tx_buf;
static int                e_tx_idx;

static inline void e_wr(uint32_t off, uint32_t v) { e_regs[off / 4] = v; }
static inline uint32_t e_rd(uint32_t off) { return e_regs[off / 4]; }

static int e1000_probe(WJZKernel_pci_dev_t *dev) {
    if (dev->vendor != 0x8086) return 0;
    switch (dev->device) {
    case 0x100E:   /* 82540EM  (QEMU 默认) */
    case 0x100F:   /* 82545EM */
    case 0x1015:   /* 82540EP */
    case 0x1016:   /* 82541 */
    case 0x1017:   /* 82542 */
    case 0x10D3:   /* 82574L  (VMware / 部分真机) */
    case 0x153A:   /* I217-LM (勉强兼容) */
        return 1;
    default:
        return 0;
    }
}

static int e1000_eeprom_read16(uint8_t addr, uint16_t *out) {
    e_wr(E1000_EERD, ((uint32_t)addr << 8) | 1u);
    for (int i = 0; i < 20; i++) {
        uint32_t v = e_rd(E1000_EERD);
        if (v & 0x10u) {                     /* DONE */
            *out = (uint16_t)(v >> 16);
            return 0;
        }
        WJZKernel_timer_sleep_ms(1);
    }
    return -1;
}

static int e1000_read_mac(void) {
    uint16_t w[3];
    int ok = 1;
    for (int i = 0; i < 3; i++)
        if (e1000_eeprom_read16((uint8_t)i, &w[i]) != 0) ok = 0;

    if (ok && (w[0] | w[1] | w[2])) {        /* 全 0 说明 EEPROM 没读到 */
        g_mac[0] = (uint8_t)(w[0] & 0xFF);
        g_mac[1] = (uint8_t)(w[0] >> 8);
        g_mac[2] = (uint8_t)(w[1] & 0xFF);
        g_mac[3] = (uint8_t)(w[1] >> 8);
        g_mac[4] = (uint8_t)(w[2] & 0xFF);
        g_mac[5] = (uint8_t)(w[2] >> 8);
        return 0;
    }

    /* 退路: 直接读 RAL/RAH */
    uint32_t ral = e_rd(E1000_RAL);
    uint32_t rah = e_rd(E1000_RAH);
    if (!(ral | rah)) return -1;
    g_mac[0] = (uint8_t)(ral & 0xFF);
    g_mac[1] = (uint8_t)((ral >> 8) & 0xFF);
    g_mac[2] = (uint8_t)((ral >> 16) & 0xFF);
    g_mac[3] = (uint8_t)((ral >> 24) & 0xFF);
    g_mac[4] = (uint8_t)(rah & 0xFF);
    g_mac[5] = (uint8_t)((rah >> 8) & 0xFF);
    return 0;
}

static int e1000_init(WJZKernel_pci_dev_t *dev) {
    uint32_t bar0 = dev->bar[0] & 0xFFFFFFF0u;
    if (!bar0) return -3;
    e_regs = (volatile uint32_t *)(uintptr_t)bar0;

    /* 复位 */
    e_wr(E1000_CTRL, e_rd(E1000_CTRL) | CTRL_RST);
    WJZKernel_timer_sleep_ms(2);
    for (int i = 0; i < 100; i++) {
        if (!(e_rd(E1000_CTRL) & CTRL_RST)) break;
        WJZKernel_timer_sleep_ms(1);
    }

    e_wr(E1000_IMS, 0);
    e_wr(E1000_ICR, 0xFFFFFFFFu);

    if (e1000_read_mac() != 0) return -4;

    for (uint32_t i = 0; i < 128; i++)
        e_wr(E1000_MTA + i * 4, 0);

    e_wr(E1000_RAL, (uint32_t)g_mac[0] | ((uint32_t)g_mac[1] << 8) |
                    ((uint32_t)g_mac[2] << 16) | ((uint32_t)g_mac[3] << 24));
    e_wr(E1000_RAH, (uint32_t)g_mac[4] | ((uint32_t)g_mac[5] << 8) | 0x80000000u);

    /* RX 环 */
    e_rx_ring = (e1000_rx_desc_t *)WJZKernel_mm_alloc_pages(0);
    if (!e_rx_ring) return -5;
    memset(e_rx_ring, 0, 4096);
    for (int i = 0; i < E1000_RX_DESC; i++) {
        e_rx_buf[i] = (uint8_t *)WJZKernel_mm_alloc_pages(0);
        if (!e_rx_buf[i]) return -5;
        memset(e_rx_buf[i], 0, 4096);
        e_rx_ring[i].addr = (uint64_t)(uintptr_t)e_rx_buf[i];
        e_rx_ring[i].status = 0;
    }
    e_rx_idx = 0;

    e_wr(E1000_RDBAL, (uint32_t)(uintptr_t)e_rx_ring);
    e_wr(E1000_RDBAH, (uint32_t)((uint64_t)(uintptr_t)e_rx_ring >> 32));
    e_wr(E1000_RDLEN, E1000_RX_DESC * 16);
    e_wr(E1000_RDH, 0);
    e_wr(E1000_RDT, E1000_RX_DESC - 1);
    e_wr(E1000_RCTL, RCTL_EN | RCTL_UPE | RCTL_MPE | RCTL_BAM | RCTL_SECRC);

    /* TX 环 */
    e_tx_ring = (e1000_tx_desc_t *)WJZKernel_mm_alloc_pages(0);
    e_tx_buf  = (uint8_t *)WJZKernel_mm_alloc_pages(0);
    if (!e_tx_ring || !e_tx_buf) return -6;
    memset(e_tx_ring, 0, 4096);
    memset(e_tx_buf, 0, 4096);

    e_wr(E1000_TDBAL, (uint32_t)(uintptr_t)e_tx_ring);
    e_wr(E1000_TDBAH, (uint32_t)((uint64_t)(uintptr_t)e_tx_ring >> 32));
    e_wr(E1000_TDLEN, E1000_TX_DESC * 16);
    e_wr(E1000_TDH, 0);
    e_wr(E1000_TDT, 0);
    e_wr(E1000_TCTL, TCTL_EN | TCTL_PSP | TCTL_CT | TCTL_COLD);
    e_wr(E1000_TIPG, 10 | (8 << 10) | (6 << 20));

    /* LINK_UP 在 STATUS bit1 —— 插着网线才是 1 */
    g_link = (e_rd(E1000_STATUS) & 0x2u) ? 1 : 0;
    return 0;
}

static int e1000_send(const void *frame, int len) {
    if (!e_regs || len <= 0 || len > 2048) return -1;

    e1000_tx_desc_t *d = &e_tx_ring[e_tx_idx];
    d->status = 0;

    memcpy(e_tx_buf, frame, (size_t)len);
    if (len < 60) {
        memset(e_tx_buf + len, 0, (size_t)(60 - len));
        len = 60;
    }

    d->addr = (uint64_t)(uintptr_t)e_tx_buf;
    d->length = (uint16_t)len;
    d->cso = 0;
    d->cmd = 0x0B;                 /* EOP | IFCS | RS */
    d->css = 0;
    d->special = 0;

    e_tx_idx = (e_tx_idx + 1) % E1000_TX_DESC;
    e_wr(E1000_TDT, (uint32_t)e_tx_idx);

    for (int i = 0; i < 200; i++) {
        if (d->status & 1) return 0;
        WJZKernel_timer_sleep_ms(1);
    }
    return -1;
}

static void e1000_poll(void) {
    if (!e_regs) return;
    for (;;) {
        e1000_rx_desc_t *d = &e_rx_ring[e_rx_idx];
        if (!(d->status & 1)) break;

        int len = d->length;
        if (len > 0) WJZKernel_net_input(e_rx_buf[e_rx_idx], len);

        d->status = 0;
        e_wr(E1000_RDT, (uint32_t)e_rx_idx);
        e_rx_idx = (e_rx_idx + 1) % E1000_RX_DESC;
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  驱动表
 * ═══════════════════════════════════════════════════════════════ */

/* Marvell Yukon-2: 不用 probe/init (它的识别和上电在 `net up` 里单独做,
 * 那样开机不会被一块未必能用的网卡拖住)。这里只提供收发接口。 */
static int mv_probe(WJZKernel_pci_dev_t *dev) {
    return WJZKernel_mv_is_marvell(dev->vendor, dev->device);
}

static const nic_driver_t g_drivers[] = {
    { "e1000", e1000_probe, e1000_init, e1000_send, e1000_poll },
    { "marvell", mv_probe, NULL, WJZKernel_mv_hw_send, WJZKernel_mv_hw_poll },
    { NULL, NULL, NULL, NULL, NULL }
};

/* 由 `net up` 在 PHY + 描述符环都就绪之后调用: 把网卡交给协议栈。
 * 返回 0 = 已接管。 */
int WJZKernel_nic_use_marvell(void) {
    if (!WJZKernel_mv_net_ready()) return -1;
    for (int i = 0; g_drivers[i].name; i++) {
        if (strcmp(g_drivers[i].name, "marvell") != 0) continue;
        g_drv = &g_drivers[i];
        memcpy(g_mac, WJZKernel_mv_mac(), 6);
        mac_to_str(g_mac, g_mac_str);
        strcpy(g_name, "marvell");
        g_ready = 1;
        g_link = WJZKernel_mv_link();
        return 0;
    }
    return -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  探测
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    WJZKernel_pci_dev_t dev[16];
    int n;
} nic_list_t;

static int collect_nic(WJZKernel_pci_dev_t *d, void *ctx) {
    nic_list_t *l = (nic_list_t *)ctx;
    if (d->class_code != 0x02 || d->subclass != 0x00) return 0;
    if (l->n < 16) l->dev[l->n++] = *d;
    return 0;
}


static char *append_hex4(char *p, uint16_t v) {
    static const char hex[] = "0123456789abcdef";
    *p++ = hex[(v >> 12) & 15];
    *p++ = hex[(v >> 8) & 15];
    *p++ = hex[(v >> 4) & 15];
    *p++ = hex[v & 15];
    return p;
}

/* 把没驱动的网卡型号写进 g_diag, 例如 "8086:15b8";
 * 认得出家族的 (Marvell Yukon-2 / virtio) 直接给中文提示。 */
static char *put_str(char *p, const char *s) {
    while (*s) *p++ = *s++;
    return p;
}

static void diag_unsupported(WJZKernel_pci_dev_t *d) {
    char *p = g_diag;
    if (WJZKernel_mv_is_marvell(d->vendor, d->device)) {
        p = put_str(p, "Marvell ");
        p = put_str(p, WJZKernel_mv_devname(d->device));
        p = put_str(p, " 驱动未实现 (试试 `net probe` 识别)");
        *p = 0;
        return;
    }
    if (d->vendor == 0x1AF4) {
        p = put_str(p, "virtio-net 未驱动: QEMU 请改用 -device e1000");
        *p = 0;
        return;
    }
    if (d->vendor == 0x10EC) {
        p = put_str(p, "Realtek 网卡未驱动: ");
        p = append_hex4(p, d->vendor);
        *p++ = ':';
        p = append_hex4(p, d->device);
        *p = 0;
        return;
    }
    p = put_str(p, "网卡未驱动: ");
    p = append_hex4(p, d->vendor);
    *p++ = ':';
    p = append_hex4(p, d->device);
    *p = 0;
}

int WJZKernel_nic_init(void) {
    nic_list_t list;
    memset(&list, 0, sizeof(list));

    g_ready = 0;
    g_link = 0;
    g_diag[0] = 0;

    WJZKernel_pci_scan(collect_nic, &list);

    if (list.n == 0) {
        const char *m = "没有找到 PCI 网卡 (虚拟机要加 -device e1000)";
        int i = 0;
        while (m[i] && i < (int)sizeof(g_diag) - 1) { g_diag[i] = m[i]; i++; }
        g_diag[i] = 0;
        return -1;
    }

    for (int k = 0; k < list.n; k++) {
        WJZKernel_pci_dev_t *dev = &list.dev[k];
        for (int i = 0; g_drivers[i].name; i++) {
            if (!g_drivers[i].probe(dev)) continue;

            WJZKernel_pci_enable(dev, 1, 1, 1);
            if (g_drivers[i].init(dev) != 0) continue;

            g_drv = &g_drivers[i];
            mac_to_str(g_mac, g_mac_str);
            {
                const char *nm = g_drivers[i].name;
                int j = 0;
                while (nm[j] && j < (int)sizeof(g_name) - 1) { g_name[j] = nm[j]; j++; }
                g_name[j] = 0;
            }
            g_ready = 1;
            return 0;
        }
    }

    /* 一块都没驱动起来: 记下第一块的型号, 让人能查 */
    diag_unsupported(&list.dev[0]);
    return -2;
}

int WJZKernel_nic_ready(void) { return g_ready; }
int WJZKernel_nic_link_up(void) { return g_link; }
const uint8_t *WJZKernel_nic_mac(void) { return g_mac; }
const char *WJZKernel_nic_name(void) { return g_name[0] ? g_name : "none"; }
const char *WJZKernel_nic_diag(void) { return g_diag; }

int WJZKernel_nic_send(const void *frame, int len) {
    if (!g_ready || !g_drv) return -1;
    return g_drv->send(frame, len);
}

void WJZKernel_nic_poll(void) {
    if (!g_ready || !g_drv) return;
    g_drv->poll();
}

void WJZKernel_nic_poll_irq(void) {
    WJZKernel_nic_poll();
}
