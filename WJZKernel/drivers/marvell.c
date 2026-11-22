/*
 * drivers/marvell.c — Marvell Yukon-2 (88E8040 / 88E8055 / 88E8070 …) 识别
 *
 * 为什么要单独一个文件: 很多笔记本/一体机的板载有线网卡是 Marvell
 * Yukon-2 家族 (例如 88E8040, vendor:device = 11ab:4354), 而本内核原来
 * 只驱动 Intel e1000, 于是插上网线也永远是"没有可用网卡"。
 *
 * 现状: **只做只读识别** —— 读芯片 ID、MAC 地址、PHY 链路/速率/双工,
 * 不动 DMA 环、不发包。原因很实在: Yukon-2 的收发要配 SRAM 缓冲 + 三个
 * 描述符环 (TX / RX / 状态环), 写错一个寄存器就会让设备 DMA 到内核内存,
 * 而且这台开发机没有该硬件、QEMU 也不模拟它 —— 没有验证手段的 DMA 代码
 * 不该直接塞进启动路径。
 *
 * 所以这里所有操作都是: 有界循环 + 只读寄存器 (最多一次有界软复位),
 * 即使芯片不在/被固件关掉, 也只会打印"读不到", 绝不会挂住启动。
 *
 * 寄存器偏移全部取自 Linux 的 sky2 驱动 (sky2.h), 不是猜的:
 *   B0_CTST 0x0004 / CS_RST_SET=1 / CS_RST_CLR=2
 *   B2_CHIP_ID 0x011b, B2_MAC_CFG 0x011a, B2_MAC_1 0x0100, B2_MAC_2 0x0108
 *   GMAC 端口0 基址 0x2800, GM_SMI_CTRL 0x0080, GM_SMI_DATA 0x0084
 *   PHY(0) 寄存器: 0x01 基本状态, 0x02 ID0, 0x11 厂商状态
 */

#include "WJZKernel.h"
#include "pci.h"
#include "net.h"
#include <stdint.h>
#include <string.h>

#define MV_VENDOR   0x11AB

/* ── 寄存器 ─────────────────────────────────────────────────── */
#define B0_CTST        0x0004
#define CS_RST_SET     0x0001
#define CS_RST_CLR     0x0002

#define B2_CHIP_ID     0x011b
#define B2_MAC_CFG     0x011a
#define B2_MAC_1       0x0100
#define B2_MAC_2       0x0108

#define BASE_GMAC_1    0x2800
#define GM_SMI_CTRL    0x0080
#define GM_SMI_DATA    0x0084

#define GM_SMI_CT_PHY_A_MSK  (0x1fu << 11)
#define GM_SMI_CT_REG_A_MSK  (0x1fu << 6)
#define GM_SMI_CT_OP_RD      (1u << 5)
#define GM_SMI_CT_RD_VAL     (1u << 4)
#define GM_SMI_CT_BUSY       (1u << 3)
#define GM_SMI_CT_PHY_AD(x)  (((uint16_t)(x) << 11) & GM_SMI_CT_PHY_A_MSK)
#define GM_SMI_CT_REG_AD(x)  (((uint16_t)(x) << 6) & GM_SMI_CT_REG_A_MSK)

/* PHY 寄存器 */
#define PHY_MARV_STAT       0x01
#define PHY_MARV_ID0        0x02
#define PHY_MARV_PHY_STAT   0x11

#define PHY_M_PS_SPEED_MSK  (3u << 14)
#define PHY_M_PS_SPEED_1000 (1u << 15)
#define PHY_M_PS_SPEED_100  (1u << 14)
#define PHY_M_PS_FULL_DUP   (1u << 13)
#define PHY_M_PS_LINK_UP    (1u << 10)

/* 链路状态位 (PHY_MARV_STAT) */
#define PHY_M_STAT_LINK     (1u << 2)
#define PHY_M_STAT_AN_DONE  (1u << 5)

/* ── 状态 ───────────────────────────────────────────────────── */
static volatile uint8_t *g_mv_mmio;
static WJZKernel_pci_dev_t g_mv_dev;
static int      g_mv_found;
static int      g_mv_chip;
static uint8_t  g_mv_mac[6];
static int      g_mv_link;
static int      g_mv_speed;
static int      g_mv_duplex;
static char     g_mv_name[28];
static char     g_mv_summary[128];

/* ── 寄存器读写 ─────────────────────────────────────────────── */

static inline uint32_t mv_rd32(uint32_t off) {
    return *(volatile uint32_t *)(g_mv_mmio + off);
}
static inline uint16_t mv_rd16(uint32_t off) {
    return (uint16_t)(mv_rd32(off & ~3u) >> ((off & 2u) * 8));
}
static inline uint8_t mv_rd8(uint32_t off) {
    return (uint8_t)(mv_rd32(off & ~3u) >> ((off & 3u) * 8));
}
static inline void mv_wr16(uint32_t off, uint16_t v) {
    uint32_t base = off & ~3u;
    uint32_t cur = mv_rd32(base);
    uint32_t shift = (off & 2u) * 8;
    cur &= ~(0xFFFFu << shift);
    cur |= ((uint32_t)v) << shift;
    *(volatile uint32_t *)(g_mv_mmio + base) = cur;
}
static inline void mv_wr8(uint32_t off, uint8_t v) {
    uint32_t base = off & ~3u;
    uint32_t cur = mv_rd32(base);
    uint32_t shift = (off & 3u) * 8;
    cur &= ~(0xFFu << shift);
    cur |= ((uint32_t)v) << shift;
    *(volatile uint32_t *)(g_mv_mmio + base) = cur;
}

/* ── PHY (MDIO) ─────────────────────────────────────────────── */

/* 返回 0 成功。全部有界: 100 次 × 1ms。 */
static int mv_mdio_read(uint16_t reg, uint16_t *out) {
    mv_wr16(BASE_GMAC_1 + GM_SMI_CTRL,
            GM_SMI_CT_PHY_AD(0) | GM_SMI_CT_REG_AD(reg) | GM_SMI_CT_OP_RD);

    for (int i = 0; i < 100; i++) {
        uint16_t c = mv_rd16(BASE_GMAC_1 + GM_SMI_CTRL);
        if (c == 0xFFFFu) return -1;                 /* 设备不响应 */
        if (c & GM_SMI_CT_RD_VAL) {
            *out = mv_rd16(BASE_GMAC_1 + GM_SMI_DATA);
            return 0;
        }
        WJZKernel_timer_sleep_ms(1);
    }
    return -2;
}

/* ── 型号表 ─────────────────────────────────────────────────── */

static const char *mv_chip_name(int id) {
    switch (id) {
    case 0xB3: return "Yukon-2 XL";
    case 0xB4: return "Yukon-2 EC Ultra";
    case 0xB5: return "Yukon-2 Extreme";
    case 0xB6: return "Yukon-2 EC";
    case 0xB7: return "Yukon-2 FE";
    case 0xB8: return "Yukon-2 FE+ (88E8040 系列)";
    case 0xB9: return "Yukon-2 Supreme";
    case 0xBA: return "Yukon-2 Ultra 2";
    default:   return "Yukon-2 (未知子型号)";
    }
}

static const char *mv_dev_name(uint16_t dev) {
    switch (dev) {
    case 0x4340: case 0x4341: case 0x4342: case 0x4343:
    case 0x4344: case 0x4345: case 0x4346: case 0x4347:
        return "Yukon-2 (88E8021/8022/8061/8062 系列)";
    case 0x4350: case 0x4351: return "Yukon-2 (88E8035/8036)";
    case 0x4352: case 0x4353: return "Yukon-2 (88E8038/8039)";
    case 0x4354: case 0x4355: return "Yukon-2 FE+ (88E8040/8040T)";
    case 0x4356: case 0x4357: return "Yukon-2 (88E8053/8055)";
    case 0x4358: case 0x4359: return "Yukon-2 (88E8056/8070)";
    case 0x4360: case 0x4361: return "Yukon-2 (88E8057/8058)";
    case 0x4362: case 0x4363: return "Yukon-2 (88E8071/8072)";
    case 0x4364: case 0x4365: return "Yukon-2 (88E8075)";
    default: return "Yukon-2 (未知型号)";
    }
}

int WJZKernel_mv_is_marvell(uint16_t vendor, uint16_t device) {
    if (vendor != MV_VENDOR) return 0;
    return (device >= 0x4340 && device <= 0x4370);
}

/* ── 识别 ───────────────────────────────────────────────────── */

static int mv_find_dev(WJZKernel_pci_dev_t *out);

typedef struct {
    WJZKernel_pci_dev_t dev;
    int found;
} mv_scan_t;

static int mv_scan_cb(WJZKernel_pci_dev_t *d, void *ctx) {
    mv_scan_t *s = (mv_scan_t *)ctx;
    if (!WJZKernel_mv_is_marvell(d->vendor, d->device)) return 0;
    s->dev = *d;
    s->found = 1;
    return 1;                    /* 找到一个就停 */
}

static int mv_find_dev(WJZKernel_pci_dev_t *out) {
    mv_scan_t s;
    memset(&s, 0, sizeof(s));
    WJZKernel_pci_scan(mv_scan_cb, &s);
    if (!s.found) return -1;
    *out = s.dev;
    return 0;
}

/* 取 MMIO 基址: Yukon-2 的寄存器在 BAR1 (mem); 少数板子只给 BAR0。 */
static uint32_t mv_mmio_bar(const WJZKernel_pci_dev_t *d) {
    uint32_t bar = d->bar[1];
    if ((bar & ~0xFu) == 0) bar = d->bar[0];
    if (bar & 0x1u) return 0;              /* I/O 空间, 不是我们想要的 */
    return bar & ~0xFu;
}

/* 有界软复位: 只在芯片 ID 读不出来时用 (设备可能停在 D3/reset 状态) */
static void mv_soft_reset(void) {
    mv_wr8(B0_CTST, CS_RST_SET);
    WJZKernel_timer_sleep_ms(2);
    mv_wr8(B0_CTST, CS_RST_CLR);
    WJZKernel_timer_sleep_ms(20);
}

int WJZKernel_mv_identify(void) {
    WJZKernel_pci_dev_t d;
    g_mv_found = 0;
    g_mv_summary[0] = 0;

    if (mv_find_dev(&d) != 0) {
        strcpy(g_mv_summary, "没有找到 Marvell Yukon-2 网卡");
        return -1;
    }
    g_mv_dev = d;

    uint32_t bar = mv_mmio_bar(&d);
    if (!bar) {
        strcpy(g_mv_summary, "找到 Yukon-2, 但 BAR 不是 MMIO");
        return -2;
    }
    g_mv_mmio = (volatile uint8_t *)(uintptr_t)bar;
    WJZKernel_pci_enable(&d, 0, 1, 0);

    int id = mv_rd8(B2_CHIP_ID);
    if (id == 0xFF || id == 0x00) {
        /* 芯片没响应: 做一次有界复位再读 */
        mv_soft_reset();
        id = mv_rd8(B2_CHIP_ID);
    }
    g_mv_chip = id;

    const char *nm = mv_chip_name(id);
    int k = 0;
    for (const char *p = nm; *p && k < (int)sizeof(g_mv_name) - 1; p++) g_mv_name[k++] = *p;
    g_mv_name[k] = 0;

    if (id == 0xFF || id == 0x00) {
        /* 复位也没用: 设备被固件关着 / 不在 D0。给个明确的结论。 */
        strcpy(g_mv_summary, "Yukon-2 存在但不响应 (固件可能已关闭, 或未上电)");
        return -3;
    }

    /* MAC 地址: B2_MAC_1 是 MAC[0..3], B2_MAC_2 低 16 位是 MAC[4..5] */
    /* MAC 是 6 个**连续字节**, 放在 B2_MAC_1 (0x0100) 开始的地方
     * (sky2 里就是 memcpy_fromio(addr, regs + B2_MAC_1, 6))。
     * 所以 MAC4/5 在 0x0104 的低 16 位, 不是 B2_MAC_2(0x0108) ——
     * 之前读 0x0108 导致真机上后两字节是错的 (00:24:54:9c:00:24)。 */
    uint32_t m1 = mv_rd32(B2_MAC_1);
    uint32_t m2 = mv_rd32(B2_MAC_1 + 4);
    g_mv_mac[0] = (uint8_t)(m1);
    g_mv_mac[1] = (uint8_t)(m1 >> 8);
    g_mv_mac[2] = (uint8_t)(m1 >> 16);
    g_mv_mac[3] = (uint8_t)(m1 >> 24);
    g_mv_mac[4] = (uint8_t)(m2);
    g_mv_mac[5] = (uint8_t)(m2 >> 8);

    /* 链路状态 */
    uint16_t stat = 0, phystat = 0;
    g_mv_link = 0;
    g_mv_speed = 0;
    g_mv_duplex = 0;

    if (mv_mdio_read(PHY_MARV_STAT, &stat) == 0) {
        g_mv_link = (stat & PHY_M_STAT_LINK) ? 1 : 0;
    }
    if (mv_mdio_read(PHY_MARV_PHY_STAT, &phystat) == 0) {
        if (phystat & PHY_M_PS_LINK_UP) g_mv_link = 1;
        if ((phystat & PHY_M_PS_SPEED_MSK) == PHY_M_PS_SPEED_1000) g_mv_speed = 1000;
        else if ((phystat & PHY_M_PS_SPEED_MSK) == PHY_M_PS_SPEED_100) g_mv_speed = 100;
        else g_mv_speed = 10;
        g_mv_duplex = (phystat & PHY_M_PS_FULL_DUP) ? 2 : 1;
    }

    g_mv_found = 1;
    return 0;
}

int WJZKernel_mv_present(void) { return g_mv_found; }
int WJZKernel_mv_chip_id(void) { return g_mv_chip; }
const uint8_t *WJZKernel_mv_mac(void) { return g_mv_mac; }
const char *WJZKernel_mv_name(void) { return g_mv_name; }
int WJZKernel_mv_link(void) { return g_mv_link; }
int WJZKernel_mv_speed(void) { return g_mv_speed; }
int WJZKernel_mv_duplex(void) { return g_mv_duplex; }

const char *WJZKernel_mv_devname(uint16_t device) {
    return mv_dev_name(device);
}

/* ═══════════════════════════════════════════════════════════════
 *  阶段二: PHY/MAC 上电 + 自协商 (仍然不做 DMA, 不发包)
 *
 *  目的: 验证我们能把这块芯片真的"带起来" —— 上电、复位 GMAC/PHY、
 *  开自协商、把 PHY 的速率/双工同步到 MAC 的 GM_GP_CTRL。这一层通不过,
 *  后面的描述符环一定也用不了; 这一层过了, 剩下就只是环的搬运。
 *
 *  全程不碰: 描述符环地址、总线主控 (bus master)。所以即使写错寄存器,
 *  也不可能让设备 DMA 到内核内存 —— 最坏结果是"链路起不来"。
 * ═══════════════════════════════════════════════════════════════ */

/* 端口 0 的 SK 寄存器 (SK_REG(0, reg) = reg) */
#define SK_GMAC_CTRL    0x0f00
#define SK_GPHY_CTRL    0x0f04
#define SK_GMAC_IRQ_MSK 0x0f0c
#define GMC_RST_CLR     (1u << 1)
#define GPC_RST_SET     (1u << 0)
#define GPC_RST_CLR     (1u << 1)

/* GMAC 窗口 (0x2800 起) 里的寄存器 */
#define GMA_GM_GP_CTRL      0x0004
#define GMA_GM_RX_CTRL      0x000c

#define GM_GPCR_RX_ENA   (1u << 11)
#define GM_GPCR_TX_ENA   (1u << 12)
#define GM_GPCR_DUP_FULL (1u << 5)
#define GM_GPCR_SPEED_100 (1u << 3)
#define GM_GPCR_GIGS_ENA (1u << 7)

#define GM_RXCR_UCF_ENA  (1u << 15)
#define GM_RXCR_MCF_ENA  (1u << 14)
#define GM_RXCR_CRC_DIS  (1u << 13)

/* PHY (Marvell, 地址 0) */
#define PHY_CTRL        0x00
#define PHY_STAT        0x01
#define PHY_AUNE_ADV    0x04

#define PHY_CT_RESET     (1u << 15)
#define PHY_CT_ANE       (1u << 12)
#define PHY_CT_PDOWN     (1u << 11)
#define PHY_CT_RESTART   (1u << 9)

#define PHY_M_AN_100_FD  (1u << 8)
#define PHY_M_AN_100_HD  (1u << 7)
#define PHY_M_AN_10_FD   (1u << 6)
#define PHY_M_AN_10_HD   (1u << 5)
#define PHY_M_AN_PC      (1u << 10)
#define PHY_M_AN_ASP     (1u << 11)

#define PHY_ST_LINK      (1u << 2)

/* PHY 厂商状态寄存器 0x11 的位 */
#define PHY_M_PS_SPEED_MSK  (3u << 14)
#define PHY_M_PS_SPEED_1000 (1u << 15)
#define PHY_M_PS_SPEED_100  (1u << 14)
#define PHY_M_PS_FULL_DUP   (1u << 13)

/* B0/B2 全局寄存器 */
#define B0_POWER_CTRL    0x0007
#define PC_VAUX_ENA      (1u << 7)
#define PC_VCC_ENA       (1u << 5)
#define PC_VAUX_OFF      (1u << 2)
#define PC_VCC_ON        (1u << 1)
#define B2_Y2_CLK_CTRL   0x0120
#define Y2_CLK_DIV_DIS   (1u << 0)
#define B2_Y2_CLK_GATE   0x011d

/* 写 GMAC 窗口里的 16 位寄存器 */
static inline void gma_wr16(uint16_t reg, uint16_t v) {
    mv_wr16(BASE_GMAC_1 + reg, v);
}
static inline uint16_t gma_rd16(uint16_t reg) {
    return mv_rd16(BASE_GMAC_1 + reg);
}

/* 32 位写 (mv_wr16 只有 16 位) */
static inline void mv_wr32(uint32_t off, uint32_t v) {
    *(volatile uint32_t *)(g_mv_mmio + off) = v;
}

/* MDIO 写 */
static int mv_mdio_write(uint16_t reg, uint16_t val) {
    mv_wr16(BASE_GMAC_1 + GM_SMI_DATA, val);
    mv_wr16(BASE_GMAC_1 + GM_SMI_CTRL,
            GM_SMI_CT_PHY_AD(0) | GM_SMI_CT_REG_AD(reg));   /* 0 = 写 */
    for (int i = 0; i < 100; i++) {
        uint16_t c = mv_rd16(BASE_GMAC_1 + GM_SMI_CTRL);
        if (c == 0xFFFFu) return -1;
        if (!(c & GM_SMI_CT_BUSY)) return 0;
        WJZKernel_timer_sleep_ms(1);
    }
    return -2;
}

/* 阶段打印 (卡住时最后一行就是现场) */
static void mv_stage(int n, int total, const char *what) {
    WJZKernel_console_printf("  [%d/%d] %s\n", n, total, what);
}

int WJZKernel_mv_link_up(void) {
    if (!g_mv_mmio) {
        if (WJZKernel_mv_identify() != 0) return -1;
    }
    const int N = 6;

    /* 1. 上电 (VCC), 关时钟分频 */
    mv_stage(1, N, "上电 / 时钟");
    mv_wr8(B0_POWER_CTRL, PC_VAUX_ENA | PC_VCC_ENA | PC_VAUX_OFF | PC_VCC_ON);
    mv_wr32(B2_Y2_CLK_CTRL, Y2_CLK_DIV_DIS);
    mv_wr8(B2_Y2_CLK_GATE, 0);
    WJZKernel_timer_sleep_ms(10);

    /* 2. 复位 GMAC 和 GPHY */
    mv_stage(2, N, "复位 GMAC/GPHY");
    mv_wr8(SK_GMAC_CTRL, GMC_RST_CLR);
    mv_wr8(SK_GPHY_CTRL, GPC_RST_SET);
    WJZKernel_timer_sleep_ms(2);
    mv_wr8(SK_GPHY_CTRL, GPC_RST_CLR);
    WJZKernel_timer_sleep_ms(10);

    /* 3. MAC 基础配置 */
    mv_stage(3, N, "MAC 配置");
    mv_wr8(SK_GMAC_IRQ_MSK, 0);                  /* 不开中断, 全轮询 */
    gma_wr16(GMA_GM_RX_CTRL, GM_RXCR_UCF_ENA | GM_RXCR_MCF_ENA | GM_RXCR_CRC_DIS);

    /* MAC 地址: 每个地址 6 字节, 硬件按 2+2+2 分成三个 16 位寄存器
     * (偏移 +0 / +4 / +8), gma_set_addr() 也是这么写的。
     *   GM_SRC_ADDR_1 (0x1c): 用于 pause 帧
     *   GM_SRC_ADDR_2 (0x28): 用于数据帧 */
    for (int i = 0; i < 2; i++) {
        uint16_t base = (uint16_t)(i == 0 ? 0x001c : 0x0028);
        gma_wr16(base,     (uint16_t)(g_mv_mac[0] | (g_mv_mac[1] << 8)));
        gma_wr16(base + 4, (uint16_t)(g_mv_mac[2] | (g_mv_mac[3] << 8)));
        gma_wr16(base + 8, (uint16_t)(g_mv_mac[4] | (g_mv_mac[5] << 8)));
    }

    /* 4. PHY: 取消掉电, 复位, 打开自协商 (10/100 全半双工 + 流控) */
    mv_stage(4, N, "PHY 复位 / 自协商");
    uint16_t ctl = 0;
    if (mv_mdio_read(PHY_CTRL, &ctl) != 0) return -4;
    ctl &= (uint16_t)~PHY_CT_PDOWN;
    mv_mdio_write(PHY_CTRL, ctl);

    mv_mdio_write(PHY_CTRL, PHY_CT_RESET);
    for (int i = 0; i < 100; i++) {           /* 复位要有界地等 */
        if (mv_mdio_read(PHY_CTRL, &ctl) != 0) return -5;
        if (!(ctl & PHY_CT_RESET)) break;
        WJZKernel_timer_sleep_ms(1);
    }

    mv_mdio_write(PHY_AUNE_ADV,
                  PHY_M_AN_100_FD | PHY_M_AN_100_HD |
                  PHY_M_AN_10_FD  | PHY_M_AN_10_HD |
                  PHY_M_AN_PC | PHY_M_AN_ASP);
    mv_mdio_write(PHY_CTRL, PHY_CT_ANE | PHY_CT_RESTART);

    /* 5. 等链路 (最多 8 秒; 没插网线就会超时, 这是正常结果) */
    mv_stage(5, N, "等待链路 (最多 8 秒)");
    int led = 0;
    for (int i = 0; i < 800; i++) {
        uint16_t st = 0, ps = 0;
        if (mv_mdio_read(PHY_STAT, &st) == 0 && (st & PHY_ST_LINK)) {
            led = 1;
            if (mv_mdio_read(PHY_MARV_PHY_STAT, &ps) == 0) {
                if ((ps & PHY_M_PS_SPEED_MSK) == PHY_M_PS_SPEED_1000) g_mv_speed = 1000;
                else if ((ps & PHY_M_PS_SPEED_MSK) == PHY_M_PS_SPEED_100) g_mv_speed = 100;
                else g_mv_speed = 10;
                g_mv_duplex = (ps & PHY_M_PS_FULL_DUP) ? 2 : 1;
            }
            break;
        }
        WJZKernel_timer_sleep_ms(10);
    }
    g_mv_link = led;
    if (!led) return -6;                       /* 没插网线 */

    /* 6. 把 PHY 协商结果同步到 MAC, 打开收发使能
     *    (只是 MAC 层的使能位; 没有描述符环, 收到包也无处可放) */
    mv_stage(6, N, "同步速率/双工, 打开 MAC 收发使能");
    uint16_t gp = gma_rd16(GMA_GM_GP_CTRL);
    gp |= GM_GPCR_RX_ENA | GM_GPCR_TX_ENA;
    if (g_mv_duplex == 2) gp |= GM_GPCR_DUP_FULL;
    else gp &= (uint16_t)~GM_GPCR_DUP_FULL;
    if (g_mv_speed == 1000) gp |= GM_GPCR_GIGS_ENA | GM_GPCR_SPEED_100;
    else if (g_mv_speed == 100) gp |= GM_GPCR_SPEED_100;
    else gp &= (uint16_t)~(GM_GPCR_GIGS_ENA | GM_GPCR_SPEED_100);
    gma_wr16(GMA_GM_GP_CTRL, gp);

    return 0;
}
/* 给 marvell_net.c 用的 MMIO 基址 (识别成功后才有值) */
uintptr_t WJZKernel_mv_mmio_base(void) {
    return (uintptr_t)g_mv_mmio;
}

/* 完整启动: PHY 自协商 + 描述符环。0 = 可以开始收发包。 */
int WJZKernel_mv_start(void) {
    int rc = WJZKernel_mv_link_up();
    if (rc != 0) return rc;
    rc = WJZKernel_mv_net_init();
    if (rc != 0) return -100 + rc;
    return 0;
}