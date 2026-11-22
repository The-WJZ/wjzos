/*
 * drivers/marvell_net.c — Marvell Yukon-2 收发包 (TX/RX/状态环)
 *
 * 前半段 (识别 + PHY 自协商) 在 drivers/marvell.c; 那个已经在真机上验证过:
 * 88E8040 (11ab:4354) 能读出发芯片 ID 0xb8、MAC、100M 全双工链路。这里补上
 * 真正的数据通路。
 *
 * 硬件模型 (全部照 Linux sky2 的语义实现, 寄存器偏移取自 sky2.h):
 *
 *   1. 队列 RAM: 读 B2_E_0 得到片上 RAM 大小 (4K 块数), 按 sky2_ramset 的
 *      公式把 RAM 切成 RX 段和 TX 段 (RB_* 寄存器);
 *   2. BMU: 每个队列 qset (Q_CSR 写 BMU_CLR_RESET / BMU_OPER_INIT / ...);
 *   3. 预取单元 (prefetch unit): 告诉硬件描述符环的物理地址和最后一个
 *      下标 (PREF_UNIT_ADDR_LO/HI, PREF_UNIT_LAST_IDX);
 *   4. RX 描述符是 8 字节 (addr/len/ctrl/opcode), 每个描述符指向一块
 *      收包缓冲区, 驱动提交 (put_idx) 后由硬件把整帧 DMA 进去;
 *   5. TX 描述符同样是 8 字节, opcode=OP_PACKET|HW_OWNER, ctrl 带 EOP;
 *   6. 状态环是独立的一套寄存器 (STAT_*), 每个完成事件 8 字节:
 *      {status, length, css, opcode}; 驱动轮询 HW_OWNER 位。
 *
 * 全部轮询, 不开中断。所有等待都有上限, 失败就打印阶段并返回, 不会挂死。
 */

#include "WJZKernel.h"
#include "net.h"
#include <stdint.h>
#include <string.h>

uintptr_t WJZKernel_mv_mmio_base(void);

/* ── 环与队列 ─────────────────────────────────────────────── */
#define Q_R1        0x0000      /* 接收队列 (port 0) */
#define Q_XA1       0x0280      /* 发送队列 (port 0) */
#define Q_XS1       0x0200      /* 同步队列 (只用来关掉) */

#define B8_Q_REGS    0x0400
#define B16_RAM_REGS 0x0800
#define Y2_PREF_REGS 0x0450

#define Q_ADDR(q, off)     (B8_Q_REGS + (q) + (off))
#define RB_ADDR(q, off)    (B16_RAM_REGS + (q) + (off))
#define Y2_QADDR(q, off)   (Y2_PREF_REGS + (q) + (off))

/* 队列寄存器 */
#define Q_CSR   0x34
#define Q_WM    0x40
#define Q_WM_DEFAULT 0x600

/* BMU 位 */
#define BMU_CLR_RESET  ((1u << 4) | (1u << 2) | (1u << 1))          /* 0x16 */
#define BMU_OPER_INIT  ((1u << 11) | (1u << 10) | (1u << 8) | \
                        (1u << 5) | (1u << 3))                       /* 0xD28 */
#define BMU_FIFO_OP_ON (1u << 7)

/* RAM 队列控制 */
#define RB_CTRL      0x28
#define RB_START     0x00
#define RB_END       0x04
#define RB_WP        0x08
#define RB_RP        0x0c
#define RB_RX_UTHP   0x18
#define RB_RX_LTHP   0x1c
#define RB_RX_UTPP   0x10
#define RB_RX_LTPP   0x14
#define RB_ENA_STFWD (1u << 5)
#define RB_ENA_OP_MD (1u << 3)
#define RB_RST_CLR   (1u << 1)
#define RB_RST_SET   (1u << 0)

/* 预取单元 */
#define PREF_UNIT_CTRL     0x00
#define PREF_UNIT_LAST_IDX 0x04
#define PREF_UNIT_ADDR_LO  0x08
#define PREF_UNIT_ADDR_HI  0x0c
#define PREF_UNIT_GET_IDX  0x10
#define PREF_UNIT_PUT_IDX  0x14
#define PREF_UNIT_RST_SET  (1u << 0)
#define PREF_UNIT_RST_CLR  (1u << 1)
#define PREF_UNIT_OP_ON    (1u << 3)

/* 状态环 */
#define STAT_CTRL          0x0e80
#define STAT_LAST_IDX      0x0e84
#define STAT_LIST_ADDR_LO  0x0e88
#define STAT_LIST_ADDR_HI  0x0e8c
#define SC_STAT_RST_SET    (1u << 0)
#define SC_STAT_RST_CLR    (1u << 1)
#define SC_STAT_OP_ON      (1u << 3)

/* 描述符 opcode / 状态位 */
#define OP_ADDR64  0x21
#define OP_PACKET  0x41
#define OP_RXSTAT  0x60
#define HW_OWNER   0x80
#define EOP        0x80

#define GMR_FS_LEN     (0x7fffu << 16)
#define GMR_FS_RX_OK   (1u << 8)
#define GMR_FS_ANY_ERR ((1u << 0) | (1u << 1) | (1u << 3) | (1u << 4) | \
                        (1u << 5) | (1u << 11) | (1u << 12))

/* 环大小 */
#define RX_LE_SIZE   128        /* 2 的幂; [0] 放 ADDR64, [1..64] 放收包描述符 */
#define RX_PKTS      64
#define RX_BUF_SIZE  2048
#define TX_LE_SIZE   64
#define ST_LE_SIZE   256

typedef struct __attribute__((packed)) {
    uint32_t addr;
    uint16_t length;
    uint8_t  ctrl;
    uint8_t  opcode;
} mv_le_t;

typedef struct __attribute__((packed)) {
    uint32_t status;
    uint16_t length;
    uint8_t  css;
    uint8_t  opcode;
} mv_st_le_t;

static volatile uint8_t *g_mmio;
static mv_le_t    *g_rx_le;
static mv_le_t    *g_tx_le;
static mv_st_le_t *g_st_le;
static uint8_t    *g_rx_buf[RX_PKTS];
static uint8_t    *g_tx_buf;

static int g_rx_next;        /* 下一个待消费的收包槽 */
static int g_rx_put;         /* 下一个要提交的描述符下标 */
static int g_tx_prod;
static int g_st_idx;
static int g_ready;

/* ── 寄存器读写 ─────────────────────────────────────────── */
static inline uint32_t r32(uint32_t off) { return *(volatile uint32_t *)(g_mmio + off); }
static inline uint16_t r16(uint32_t off) { return (uint16_t)(r32(off & ~3u) >> ((off & 2u) * 8)); }
static inline uint8_t  r8(uint32_t off)  { return (uint8_t)(r32(off & ~3u) >> ((off & 3u) * 8)); }
static inline void w32(uint32_t off, uint32_t v) { *(volatile uint32_t *)(g_mmio + off) = v; }
static inline void w16(uint32_t off, uint16_t v) {
    uint32_t b = off & ~3u, cur = r32(b), sh = (off & 2u) * 8;
    w32(b, (cur & ~(0xFFFFu << sh)) | ((uint32_t)v << sh));
}
static inline void w8(uint32_t off, uint8_t v) {
    uint32_t b = off & ~3u, cur = r32(b), sh = (off & 3u) * 8;
    w32(b, (cur & ~(0xFFu << sh)) | ((uint32_t)v << sh));
}

/* ── 队列 RAM 分配 (对应 sky2_ramset) ───────────────────── */
static void ramset(uint16_t q, uint32_t start_kb, uint32_t space_kb) {
    uint32_t start = start_kb * (1024 / 8);
    uint32_t space = space_kb * (1024 / 8);
    uint32_t end = start + space - 1;

    w8(RB_ADDR(q, RB_CTRL), RB_RST_CLR);
    w32(RB_ADDR(q, RB_START), start);
    w32(RB_ADDR(q, RB_END), end);
    w32(RB_ADDR(q, RB_WP), start);
    w32(RB_ADDR(q, RB_RP), start);

    if (q == Q_R1) {
        uint32_t tp = space - space / 4;
        w32(RB_ADDR(q, RB_RX_UTHP), tp);
        w32(RB_ADDR(q, RB_RX_LTHP), space / 2);
        tp = space - 8192 / 8;
        w32(RB_ADDR(q, RB_RX_UTPP), tp);
        w32(RB_ADDR(q, RB_RX_LTPP), space / 4);
    } else {
        w8(RB_ADDR(q, RB_CTRL), RB_ENA_STFWD);
    }
    w8(RB_ADDR(q, RB_CTRL), RB_ENA_OP_MD);
    (void)r8(RB_ADDR(q, RB_CTRL));
}

/* ── 队列初始化 (对应 sky2_qset) ────────────────────────── */
static void qset(uint16_t q) {
    w32(Q_ADDR(q, Q_CSR), BMU_CLR_RESET);
    w32(Q_ADDR(q, Q_CSR), BMU_OPER_INIT);
    w32(Q_ADDR(q, Q_CSR), BMU_FIFO_OP_ON);
    w32(Q_ADDR(q, Q_WM), Q_WM_DEFAULT);
}

/* ── 预取单元 (对应 sky2_prefetch_init) ─────────────────── */
static void prefetch_init(uint16_t q, const void *ring, int last) {
    uintptr_t a = (uintptr_t)ring;
    w32(Y2_QADDR(q, PREF_UNIT_CTRL), PREF_UNIT_RST_SET);
    w32(Y2_QADDR(q, PREF_UNIT_CTRL), PREF_UNIT_RST_CLR);
    w32(Y2_QADDR(q, PREF_UNIT_ADDR_HI), (uint32_t)((uint64_t)a >> 32));
    w32(Y2_QADDR(q, PREF_UNIT_ADDR_LO), (uint32_t)a);
    w16(Y2_QADDR(q, PREF_UNIT_LAST_IDX), (uint16_t)last);
    w32(Y2_QADDR(q, PREF_UNIT_CTRL), PREF_UNIT_OP_ON);
    (void)r32(Y2_QADDR(q, PREF_UNIT_CTRL));
}

static void put_idx(uint16_t q, int idx) {
    __asm__ volatile("mfence" ::: "memory");
    w16(Y2_QADDR(q, PREF_UNIT_PUT_IDX), (uint16_t)idx);
}

/* ── 提交一个收包描述符 ─────────────────────────────────── */
static void rx_submit(int slot) {
    mv_le_t *le = &g_rx_le[1 + slot];
    le->addr = (uint32_t)(uintptr_t)g_rx_buf[slot];
    le->length = RX_BUF_SIZE;
    le->ctrl = 0;
    le->opcode = OP_PACKET | HW_OWNER;
    g_rx_put = 1 + slot + 1;
    put_idx(Q_R1, g_rx_put);
}

/* ── 初始化 ─────────────────────────────────────────────── */
int WJZKernel_mv_net_init(void) {
    g_mmio = (volatile uint8_t *)WJZKernel_mv_mmio_base();
    if (!g_mmio) return -1;

    /* 1. 描述符环 + 缓冲区 */
    g_rx_le = (mv_le_t *)WJZKernel_mm_alloc_pages(0);
    g_tx_le = (mv_le_t *)WJZKernel_mm_alloc_pages(0);
    g_st_le = (mv_st_le_t *)WJZKernel_mm_alloc_pages(0);
    g_tx_buf = (uint8_t *)WJZKernel_mm_alloc_pages(0);
    if (!g_rx_le || !g_tx_le || !g_st_le || !g_tx_buf) return -2;
    memset(g_rx_le, 0, 4096);
    memset(g_tx_le, 0, 4096);
    memset(g_st_le, 0, 4096);
    memset(g_tx_buf, 0, 4096);

    for (int i = 0; i < RX_PKTS; i++) {
        g_rx_buf[i] = (uint8_t *)WJZKernel_mm_alloc_pages(0);
        if (!g_rx_buf[i]) return -2;
        memset(g_rx_buf[i], 0, 4096);
    }

    /* 2. 队列 RAM: 读 B2_E_0 (4K 块数) */
    uint32_t ramsize = (uint32_t)r8(0x011c) * 4;     /* KB */
    if (ramsize > 0 && ramsize <= 4096) {
        uint32_t rxspace;
        if (ramsize < 16) rxspace = ramsize / 2;
        else rxspace = 8 + (2 * (ramsize - 16)) / 3;
        if (rxspace == 0) rxspace = 1;
        ramset(Q_R1, 0, rxspace);
        ramset(Q_XA1, rxspace, ramsize - rxspace);
        /* 关掉同步队列 */
        w8(RB_ADDR(Q_XS1, RB_CTRL), RB_RST_SET);
    }

    /* 3. 发送队列 */
    qset(Q_XA1);
    prefetch_init(Q_XA1, g_tx_le, TX_LE_SIZE - 1);
    g_tx_le[0].addr = 0;
    g_tx_le[0].length = 0;
    g_tx_le[0].ctrl = 0;
    g_tx_le[0].opcode = OP_ADDR64 | HW_OWNER;   /* 高 32 位 = 0 (内核内存 < 4GB) */
    g_tx_prod = 1;
    put_idx(Q_XA1, g_tx_prod);

    /* 4. 接收队列 */
    qset(Q_R1);
    prefetch_init(Q_R1, g_rx_le, RX_LE_SIZE - 1);
    g_rx_le[0].addr = 0;
    g_rx_le[0].length = 0;
    g_rx_le[0].ctrl = 0;
    g_rx_le[0].opcode = OP_ADDR64 | HW_OWNER;
    g_rx_put = 1;
    g_rx_next = 0;
    for (int i = 0; i < RX_PKTS; i++) {
        g_rx_le[1 + i].addr = (uint32_t)(uintptr_t)g_rx_buf[i];
        g_rx_le[1 + i].length = RX_BUF_SIZE;
        g_rx_le[1 + i].ctrl = 0;
        g_rx_le[1 + i].opcode = OP_PACKET | HW_OWNER;
    }
    g_rx_put = 1 + RX_PKTS;
    put_idx(Q_R1, g_rx_put);

    /* 5. 状态环 */
    w32(STAT_CTRL, SC_STAT_RST_SET);
    w32(STAT_CTRL, SC_STAT_RST_CLR);
    w32(STAT_LIST_ADDR_LO, (uint32_t)(uintptr_t)g_st_le);
    w32(STAT_LIST_ADDR_HI, (uint32_t)((uint64_t)(uintptr_t)g_st_le >> 32));
    w16(STAT_LAST_IDX, ST_LE_SIZE - 1);
    w32(STAT_CTRL, SC_STAT_OP_ON);
    g_st_idx = 0;

    g_ready = 1;
    return 0;
}

/* ── 发送 ───────────────────────────────────────────────── */
int WJZKernel_mv_hw_send(const void *frame, int len) {
    if (!g_ready || len <= 0 || len > 1514) return -1;

    int slot = g_tx_prod;
    if (slot >= TX_LE_SIZE) slot = g_tx_prod = 1;

    memcpy(g_tx_buf, frame, (size_t)len);
    if (len < 60) {                     /* 太短的帧有的交换机会丢 */
        memset(g_tx_buf + len, 0, (size_t)(60 - len));
        len = 60;
    }

    mv_le_t *le = &g_tx_le[slot];
    le->addr = (uint32_t)(uintptr_t)g_tx_buf;
    le->length = (uint16_t)len;
    le->ctrl = EOP;                     /* 单描述符 = 整帧 */
    le->opcode = OP_PACKET | HW_OWNER;

    g_tx_prod = slot + 1;
    if (g_tx_prod >= TX_LE_SIZE) g_tx_prod = 1;
    put_idx(Q_XA1, g_tx_prod);

    /* 有界等待: 硬件把 GET 指针推过我们这一格就算发完了 */
    for (int i = 0; i < 200; i++) {
        int got = r16(Y2_QADDR(Q_XA1, PREF_UNIT_GET_IDX));
        if (got == g_tx_prod) return 0;
        WJZKernel_timer_sleep_ms(1);
    }
    return -2;
}

/* ── 收包 / 状态环轮询 ──────────────────────────────────── */
void WJZKernel_mv_hw_poll(void) {
    if (!g_ready) return;

    for (int guard = 0; guard < ST_LE_SIZE; guard++) {
        mv_st_le_t *st = &g_st_le[g_st_idx];
        uint8_t op = st->opcode;
        if (!(op & HW_OWNER)) break;            /* 这一格还没被硬件写过 */

        uint32_t status = st->status;
        uint16_t length = st->length;
        st->opcode = 0;                         /* 交还这一格 */
        g_st_idx = (g_st_idx + 1) % ST_LE_SIZE;

        if ((op & ~HW_OWNER) == OP_RXSTAT) {
            int slot = g_rx_next;
            g_rx_next = (g_rx_next + 1) % RX_PKTS;

            int good = (status & GMR_FS_RX_OK) && !(status & GMR_FS_ANY_ERR);
            int flen = (int)((status & GMR_FS_LEN) >> 16);
            if (flen <= 0 || flen > RX_BUF_SIZE) flen = length;

            if (good && flen > 14) {
                WJZKernel_net_input(g_rx_buf[slot], flen);
            }
            rx_submit(slot);                    /* 缓冲区还回去 */
        }
        /* 其它 opcode (TX 完成等) 忽略 */
    }
}

int WJZKernel_mv_net_ready(void) { return g_ready; }
