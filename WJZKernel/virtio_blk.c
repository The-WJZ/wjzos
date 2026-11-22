/*
 * virtio_blk.c — virtio-blk 块设备 (legacy PCI, QEMU 默认的 if=virtio)
 *
 * 为什么先做 virtio 而不是 AHCI:
 *   · 协议小, 一个请求 = "头 + 数据 + 状态" 三段, 不用碰命令表/FIS;
 *   · QEMU 一条 `-drive if=virtio` 就能挂上, 验收成本低;
 *   · 它是虚拟机的"原生"块设备, 后面接 ext2 就能有真正的持久存储。
 *
 * legacy 模式 (virtio 0.9.5) 的寄存器都在 BAR0 的 IO 空间里, 队列用
 * "PFN" 方式挂: 把 desc/avail/used 三块放在同一段物理连续内存里,
 * 写一个页帧号进去就行 —— 比 modern 模式的 capability 遍历简单得多。
 *
 * 注意: 所有 vring / 请求缓冲都必须是**物理连续**的, 而且设备拿的是
 * 物理地址。本内核把低 4GB 直映射 (虚拟==物理), buddy 也在这段里分配,
 * 所以在这里 (uint64_t)(uintptr_t)ptr 就是物理地址。
 */

#include "WJZKernel.h"
#include "pci.h"
#include <stdint.h>
#include <string.h>

/* ── legacy virtio-pci 寄存器 (相对 BAR0 的 IO 口偏移) ─────────── */
#define VIO_DEVICE_FEATURES 0x00
#define VIO_GUEST_FEATURES  0x04
#define VIO_QUEUE_PFN       0x08
#define VIO_QUEUE_SIZE      0x0C
#define VIO_QUEUE_SEL       0x0E
#define VIO_QUEUE_NOTIFY    0x10
#define VIO_STATUS          0x12
#define VIO_ISR             0x13
#define VIO_CONFIG          0x14   /* virtio-blk: capacity (u64, 512B 扇区) */

#define VIRTIO_STATUS_ACKNOWLEDGE 1
#define VIRTIO_STATUS_DRIVER      2
#define VIRTIO_STATUS_DRIVER_OK   4
#define VIRTIO_STATUS_FAILED      128

#define VIRTIO_BLK_T_IN  0        /* 读 */
#define VIRTIO_BLK_T_OUT 1        /* 写 (暂不实现, 只读挂载用不到) */

#define VRING_DESC_F_NEXT  1
#define VRING_DESC_F_WRITE 2

typedef struct __attribute__((packed)) {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} vring_desc_t;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[1];      /* 实际长度 = queue_size */
} vring_avail_t;

typedef struct __attribute__((packed)) {
    uint32_t id;
    uint32_t len;
} vring_used_elem_t;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    vring_used_elem_t ring[1];
} vring_used_t;

typedef struct __attribute__((packed)) {
    uint32_t type;
    uint32_t reserved;
    uint64_t sector;
} virtio_blk_req_t;

/* ── 端口 I/O ─────────────────────────────────────────────────── */
static inline void outb_(uint16_t port, uint8_t v) {
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}
static inline void outw_(uint16_t port, uint16_t v) {
    __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port));
}
static inline void outl_(uint16_t port, uint32_t v) {
    __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port));
}
static inline uint8_t inb_(uint16_t port) {
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline uint16_t inw_(uint16_t port) {
    uint16_t v;
    __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline uint32_t inl_(uint16_t port) {
    uint32_t v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

/* ── 状态 ─────────────────────────────────────────────────────── */
#define VQ_MAX 256

static struct {
    int      present;
    uint16_t io;            /* BAR0 的 IO 基址 */
    uint16_t qsize;
    vring_desc_t *desc;
    vring_avail_t *avail;
    vring_used_t *used;
    uint16_t last_used;
    uint64_t capacity;      /* 512 字节扇区数 */
    uint64_t io_errors;
} g_vio;

static uint8_t *g_vq_mem;
static uint32_t g_vq_order;

/* 每次请求单页: 头(16B) + 数据(<=3072B) + 状态(1B), 都在一页里 */
#define VIO_DATA_OFF 512
#define VIO_MAX_SECTORS 6          /* 6×512 = 3072, 放得下 */

int WJZKernel_blk_present(void) { return g_vio.present; }
uint64_t WJZKernel_blk_capacity(void) { return g_vio.capacity; }

static int vio_find(WJZKernel_pci_dev_t *out) {
    int found = 0;
    WJZKernel_pci_dev_t d;
    if (WJZKernel_pci_find(0x01, 0x00, &d) == 0 &&
        d.vendor == 0x1AF4 && (d.device == 0x1001 || d.device == 0x1042)) {
        *out = d;
        found = 1;
    }
    return found ? 0 : -1;
}

/* 提交一个请求并等它完成 (同步轮询, 不做中断 —— 块设备读一次
 * 几毫秒, 轮询比装中断省事, 而且内核现在没有 per-device 中断路由) */
static int vio_request(uint32_t type, uint64_t lba, void *data, uint32_t bytes) {
    if (!g_vio.present) return -1;

    uint8_t *page = WJZKernel_mm_alloc_pages(0);
    if (!page) return -1;
    memset(page, 0, WJZKERNEL_PAGE_SIZE);

    virtio_blk_req_t *hdr = (virtio_blk_req_t *)page;
    hdr->type     = type;
    hdr->reserved = 0;
    hdr->sector   = lba;

    /* 写请求: 数据得先搬进这一页, 设备只会按描述符读 */
    if (type == VIRTIO_BLK_T_OUT && data)
        memcpy(page + VIO_DATA_OFF, data, bytes);

    uint8_t *status = page + WJZKERNEL_PAGE_SIZE - 1;
    *status = 0xFF;                       /* 设备写 0 = 成功 */

    g_vio.desc[0].addr  = (uint64_t)(uintptr_t)page;
    g_vio.desc[0].len   = sizeof(virtio_blk_req_t);
    g_vio.desc[0].flags = VRING_DESC_F_NEXT;
    g_vio.desc[0].next  = 1;

    g_vio.desc[1].addr  = (uint64_t)(uintptr_t)(page + VIO_DATA_OFF);
    g_vio.desc[1].len   = bytes;
    g_vio.desc[1].flags = VRING_DESC_F_NEXT |
                          ((type == VIRTIO_BLK_T_IN) ? VRING_DESC_F_WRITE : 0);
    g_vio.desc[1].next  = 2;

    g_vio.desc[2].addr  = (uint64_t)(uintptr_t)status;
    g_vio.desc[2].len   = 1;
    g_vio.desc[2].flags = VRING_DESC_F_WRITE;
    g_vio.desc[2].next  = 0;

    /* avail: 只有一个描述符链, 头永远是 desc[0] */
    uint16_t slot = (uint16_t)(g_vio.avail->idx % g_vio.qsize);
    g_vio.avail->ring[slot] = 0;
    __asm__ volatile("mfence" ::: "memory");
    g_vio.avail->idx++;
    __asm__ volatile("mfence" ::: "memory");

    outw_(g_vio.io + VIO_QUEUE_NOTIFY, 0);
    __asm__ volatile("mfence" ::: "memory");

    /* 等 used->idx 前进: 从 last_used 等到 last_used+1。
     * 必须用 volatile 读: 设备是异步写这块内存的, 普通读会被编译器
     * 提到循环外面, 于是"等到死"或"直接过"。 */
    uint16_t want = (uint16_t)(g_vio.last_used + 1);
    uint64_t spin = 0;
    while (*(volatile uint16_t *)&g_vio.used->idx != want) {
        __asm__ volatile("pause");
        if (++spin > 20000000ULL) {      /* ~几秒的超时, 别死循环 */
            g_vio.io_errors++;
            WJZKernel_mm_free_pages(page, 0);
            return -1;
        }
    }
    g_vio.last_used = want;

    int rc = (*status == 0) ? 0 : -1;
    if (rc != 0) g_vio.io_errors++;

    if (type == VIRTIO_BLK_T_IN && rc == 0 && data)
        memcpy(data, page + VIO_DATA_OFF, bytes);

    WJZKernel_mm_free_pages(page, 0);
    return rc;
}

/* 读 count 个 512 字节扇区 */
int WJZKernel_blk_read(uint64_t lba, void *buf, uint32_t count) {
    if (!g_vio.present || !buf || count == 0) return -1;

    if (lba + count > g_vio.capacity) return -1;

    uint8_t *out = buf;
    while (count > 0) {
        uint32_t n = count > VIO_MAX_SECTORS ? VIO_MAX_SECTORS : count;
        if (vio_request(VIRTIO_BLK_T_IN, lba, out, n * 512) != 0) return -1;
        lba  += n;
        count -= n;
        out  += n * 512;
    }
    return 0;
}

/* 写 count 个 512 字节扇区 */
int WJZKernel_blk_write(uint64_t lba, const void *buf, uint32_t count) {
    if (!g_vio.present || !buf || count == 0) return -1;
    if (lba + count > g_vio.capacity) return -1;

    const uint8_t *in = buf;
    while (count > 0) {
        uint32_t n = count > VIO_MAX_SECTORS ? VIO_MAX_SECTORS : count;
        if (vio_request(VIRTIO_BLK_T_OUT, lba, (void *)in, n * 512) != 0) return -1;
        lba  += n;
        count -= n;
        in   += n * 512;
    }
    return 0;
}

int WJZKernel_virtio_blk_init(void) {
    WJZKernel_pci_dev_t dev;

    if (g_vio.present) return 0;
    if (vio_find(&dev) != 0) return -1;

    uint32_t bar0 = dev.bar[0];
    if (!(bar0 & 1)) {
        /* QEMU 的 legacy virtio-blk 是 IO BAR; 如果不是, 说明是 modern
         * (device 0x1040+) 或配置异常, 这里不做 MMIO 版本 */
        return -2;
    }
    WJZKernel_pci_enable(&dev, 1, 0, 1);     /* IO + bus master */
    g_vio.io = (uint16_t)(bar0 & ~3u);

    /* 复位 → 认设备 → 设驱动 */
    outb_(g_vio.io + VIO_STATUS, 0);
    uint64_t spin = 0;
    while (inb_(g_vio.io + VIO_STATUS) != 0) {
        __asm__ volatile("pause");
        if (++spin > 1000000ULL) return -3;
    }
    outb_(g_vio.io + VIO_STATUS, VIRTIO_STATUS_ACKNOWLEDGE);
    outb_(g_vio.io + VIO_STATUS,
          VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);

    /* 特性协商: 一个都不要 (只用最基础的分段请求) */
    (void)inl_(g_vio.io + VIO_DEVICE_FEATURES);
    outl_(g_vio.io + VIO_GUEST_FEATURES, 0);

    /* 队列 0: 大小由设备决定 (QEMU 一般是 256) */
    outw_(g_vio.io + VIO_QUEUE_SEL, 0);
    uint16_t qsize = inw_(g_vio.io + VIO_QUEUE_SIZE);
    if (!qsize || qsize > VQ_MAX) return -4;
    (void)inw_(g_vio.io + VIO_QUEUE_PFN);     /* 非 0 = 队列已经在用 */

    /* vring 一段连续物理内存: desc | avail | (对齐到页) used | (对齐到页) */
    uint32_t desc_bytes  = (uint32_t)qsize * sizeof(vring_desc_t);
    uint32_t avail_bytes = 4 + 2 + 2 + 2 * qsize;   /* flags idx ring[n] used_event */
    uint32_t used_base   = (desc_bytes + avail_bytes + 4095u) & ~4095u;
    uint32_t used_bytes  = 4 + 2 + 4 + 8 * qsize;   /* flags idx ring[n] avail_event */
    uint32_t need        = (used_base + used_bytes + 4095u) & ~4095u;

    g_vq_order = 0;
    while (((uint32_t)WJZKERNEL_PAGE_SIZE << g_vq_order) < need) g_vq_order++;

    g_vq_mem = WJZKernel_mm_alloc_pages((int)g_vq_order);
    if (!g_vq_mem) return -5;
    memset(g_vq_mem, 0, need);

    g_vio.qsize = qsize;
    g_vio.desc  = (vring_desc_t *)g_vq_mem;
    g_vio.avail = (vring_avail_t *)(g_vq_mem + desc_bytes);
    g_vio.used  = (vring_used_t *)(g_vq_mem + used_base);
    g_vio.last_used = 0;

    /* legacy: 把 vring 起始页帧号写进去 (物理地址 >> 12) */
    outl_(g_vio.io + VIO_QUEUE_PFN,
          (uint32_t)((uint64_t)(uintptr_t)g_vq_mem >> 12));
    if (inl_(g_vio.io + VIO_QUEUE_PFN) == 0) return -6;

    /* 容量: config 空间的 u64 扇区数 (IO 空间里按 4 字节读两次) */
    uint32_t lo = inl_(g_vio.io + VIO_CONFIG);
    uint32_t hi = inl_(g_vio.io + VIO_CONFIG + 4);
    g_vio.capacity = ((uint64_t)hi << 32) | lo;

    outb_(g_vio.io + VIO_STATUS,
          VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_DRIVER_OK);

    g_vio.present = 1;
    return 0;
}

uint64_t WJZKernel_blk_io_errors(void) { return g_vio.io_errors; }
