/*
 * virtio_blk.c — virtio-blk 块设备 (legacy PCI, QEMU 默认的 if=virtio)
 *
 * 支持多块盘: UTM 里常见 "ISO 当可写启动盘 + ext2 数据盘" 两块 virtio。
 * 初始化时逐块探测:
 *   · 超级块 0xEF53        -> ext2 数据盘 (/mnt)
 *   · LBA 64 处 "CD001"    -> ISO9660 启动盘 (A/B 内核槽)
 * 默认块设备指向数据盘; 没有数据盘时退回第一块, 保证老的单盘用法不变。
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

#define VIRTIO_BLK_T_IN  0
#define VIRTIO_BLK_T_OUT 1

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
    uint16_t ring[1];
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

#define VQ_MAX 256
#define VIO_MAX_DEVS 4

typedef struct {
    int      present;
    uint16_t io;
    uint16_t qsize;
    vring_desc_t *desc;
    vring_avail_t *avail;
    vring_used_t *used;
    uint16_t last_used;
    uint64_t capacity;
    uint64_t io_errors;
    uint8_t *vq_mem;
    uint32_t vq_order;
} vio_dev_t;

static vio_dev_t g_vio[VIO_MAX_DEVS];
static int g_vio_count;
static int g_cur = -1;        /* WJZKernel_blk_read/write 用的默认盘 */
static int g_data = -1;       /* ext2 数据盘 */
static int g_boot = -1;       /* ISO9660 启动盘 */

#define VIO_DATA_OFF 512
#define VIO_MAX_SECTORS 64   /* 单次最多 32KB, 一页放不下, 用静态 bounce 缓冲 */

static uint8_t g_vio_bounce[VIO_DATA_OFF + VIO_MAX_SECTORS * 512 + 1]
    __attribute__((aligned(4096)));

int WJZKernel_blk_count(void) { return g_vio_count; }
int WJZKernel_blk_present(void) { return g_vio_count > 0 && g_cur >= 0; }
uint64_t WJZKernel_blk_capacity(void) {
    return (g_cur >= 0) ? g_vio[g_cur].capacity : 0;
}
uint64_t WJZKernel_blk_dev_capacity(int dev) {
    return (dev >= 0 && dev < g_vio_count) ? g_vio[dev].capacity : 0;
}
int WJZKernel_blk_data_dev(void) { return g_data; }
int WJZKernel_blk_boot_dev(void) { return g_boot; }

int WJZKernel_blk_select(int dev) {
    if (dev < 0 || dev >= g_vio_count || !g_vio[dev].present) return -1;
    g_cur = dev;
    return 0;
}

/* 提交一个请求并等它完成 (同步轮询) */
static int vio_request(int dev, uint32_t type, uint64_t lba, void *data, uint32_t bytes) {
    if (dev < 0 || dev >= g_vio_count) return -1;
    vio_dev_t *v = &g_vio[dev];
    if (!v->present) return -1;

    if (bytes > VIO_MAX_SECTORS * 512) return -1;

    uint8_t *page = g_vio_bounce;
    memset(page, 0, sizeof(virtio_blk_req_t));

    virtio_blk_req_t *hdr = (virtio_blk_req_t *)page;
    hdr->type     = type;
    hdr->reserved = 0;
    hdr->sector   = lba;

    if (type == VIRTIO_BLK_T_OUT && data)
        memcpy(page + VIO_DATA_OFF, data, bytes);

    uint8_t *status = page + VIO_DATA_OFF + bytes;
    *status = 0xFF;

    v->desc[0].addr  = (uint64_t)(uintptr_t)page;
    v->desc[0].len   = sizeof(virtio_blk_req_t);
    v->desc[0].flags = VRING_DESC_F_NEXT;
    v->desc[0].next  = 1;

    v->desc[1].addr  = (uint64_t)(uintptr_t)(page + VIO_DATA_OFF);
    v->desc[1].len   = bytes;
    v->desc[1].flags = VRING_DESC_F_NEXT |
                       ((type == VIRTIO_BLK_T_IN) ? VRING_DESC_F_WRITE : 0);
    v->desc[1].next  = 2;

    v->desc[2].addr  = (uint64_t)(uintptr_t)status;
    v->desc[2].len   = 1;
    v->desc[2].flags = VRING_DESC_F_WRITE;
    v->desc[2].next  = 0;

    uint16_t slot = (uint16_t)(v->avail->idx % v->qsize);
    v->avail->ring[slot] = 0;
    __asm__ volatile("mfence" ::: "memory");
    v->avail->idx++;
    __asm__ volatile("mfence" ::: "memory");

    outw_(v->io + VIO_QUEUE_NOTIFY, 0);
    __asm__ volatile("mfence" ::: "memory");

    uint16_t want = (uint16_t)(v->last_used + 1);
    uint64_t spin = 0;
    while (*(volatile uint16_t *)&v->used->idx != want) {
        __asm__ volatile("pause");
        if (++spin > 20000000ULL) {
            v->io_errors++;
            return -1;
        }
    }
    v->last_used = want;

    int rc = (*status == 0) ? 0 : -1;
    if (rc != 0) v->io_errors++;

    if (type == VIRTIO_BLK_T_IN && rc == 0 && data)
        memcpy(data, page + VIO_DATA_OFF, bytes);

    return rc;
}

int WJZKernel_blk_read_dev(int dev, uint64_t lba, void *buf, uint32_t count) {
    if (dev < 0 || dev >= g_vio_count || !buf || count == 0) return -1;
    vio_dev_t *v = &g_vio[dev];
    if (!v->present || lba + count > v->capacity) return -1;

    uint8_t *out = buf;
    while (count > 0) {
        uint32_t n = count > VIO_MAX_SECTORS ? VIO_MAX_SECTORS : count;
        if (vio_request(dev, VIRTIO_BLK_T_IN, lba, out, n * 512) != 0) return -1;
        lba += n;
        count -= n;
        out += n * 512;
    }
    return 0;
}

int WJZKernel_blk_write_dev(int dev, uint64_t lba, const void *buf, uint32_t count) {
    if (dev < 0 || dev >= g_vio_count || !buf || count == 0) return -1;
    vio_dev_t *v = &g_vio[dev];
    if (!v->present || lba + count > v->capacity) return -1;

    const uint8_t *in = buf;
    while (count > 0) {
        uint32_t n = count > VIO_MAX_SECTORS ? VIO_MAX_SECTORS : count;
        if (vio_request(dev, VIRTIO_BLK_T_OUT, lba, (void *)in, n * 512) != 0) return -1;
        lba += n;
        count -= n;
        in += n * 512;
    }
    return 0;
}

int WJZKernel_blk_read(uint64_t lba, void *buf, uint32_t count) {
    return WJZKernel_blk_read_dev(g_cur, lba, buf, count);
}

int WJZKernel_blk_write(uint64_t lba, const void *buf, uint32_t count) {
    return WJZKernel_blk_write_dev(g_cur, lba, buf, count);
}

/* 一块 virtio-blk 的初始化; 成功返回 0 */
static int vio_init_one(WJZKernel_pci_dev_t *dev, int idx) {
    vio_dev_t *v = &g_vio[idx];
    memset(v, 0, sizeof(*v));

    uint32_t bar0 = dev->bar[0];
    if (!(bar0 & 1)) return -2;         /* 只支持 legacy IO BAR */
    WJZKernel_pci_enable(dev, 1, 0, 1);
    v->io = (uint16_t)(bar0 & ~3u);

    outb_(v->io + VIO_STATUS, 0);
    uint64_t spin = 0;
    while (inb_(v->io + VIO_STATUS) != 0) {
        __asm__ volatile("pause");
        if (++spin > 1000000ULL) return -3;
    }
    outb_(v->io + VIO_STATUS, VIRTIO_STATUS_ACKNOWLEDGE);
    outb_(v->io + VIO_STATUS, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);

    (void)inl_(v->io + VIO_DEVICE_FEATURES);
    outl_(v->io + VIO_GUEST_FEATURES, 0);

    outw_(v->io + VIO_QUEUE_SEL, 0);
    uint16_t qsize = inw_(v->io + VIO_QUEUE_SIZE);
    if (!qsize || qsize > VQ_MAX) return -4;
    (void)inw_(v->io + VIO_QUEUE_PFN);

    uint32_t desc_bytes  = (uint32_t)qsize * sizeof(vring_desc_t);
    uint32_t avail_bytes = 4 + 2 + 2 + 2 * qsize;
    uint32_t used_base   = (desc_bytes + avail_bytes + 4095u) & ~4095u;
    uint32_t used_bytes  = 4 + 2 + 4 + 8 * qsize;
    uint32_t need        = (used_base + used_bytes + 4095u) & ~4095u;

    uint32_t order = 0;
    while (((uint32_t)WJZKERNEL_PAGE_SIZE << order) < need) order++;

    uint8_t *mem = WJZKernel_mm_alloc_pages((int)order);
    if (!mem) return -5;
    memset(mem, 0, need);

    v->qsize = qsize;
    v->desc  = (vring_desc_t *)mem;
    v->avail = (vring_avail_t *)(mem + desc_bytes);
    v->used  = (vring_used_t *)(mem + used_base);
    v->last_used = 0;
    v->vq_mem = mem;
    v->vq_order = order;

    outl_(v->io + VIO_QUEUE_PFN, (uint32_t)((uint64_t)(uintptr_t)mem >> 12));
    if (inl_(v->io + VIO_QUEUE_PFN) == 0) return -6;

    uint32_t lo = inl_(v->io + VIO_CONFIG);
    uint32_t hi = inl_(v->io + VIO_CONFIG + 4);
    v->capacity = ((uint64_t)hi << 32) | lo;
    if (v->capacity == 0) return -7;

    outb_(v->io + VIO_STATUS,
          VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_DRIVER_OK);
    v->present = 1;
    return 0;
}

struct vio_scan_ctx { int added; };

static int vio_scan_cb(WJZKernel_pci_dev_t *d, void *ctx) {
    struct vio_scan_ctx *sc = (struct vio_scan_ctx *)ctx;
    if (d->vendor != 0x1AF4) return 0;
    if (d->device != 0x1001 && d->device != 0x1042) return 0;
    if (g_vio_count >= VIO_MAX_DEVS) return 0;

    int idx = g_vio_count;
    if (vio_init_one(d, idx) == 0) {
        g_vio_count++;
        sc->added++;
    }
    return 0;
}

/* 看一块盘是不是 ext2 (超级块魔数在 1024+56) */
static int vio_is_ext2(int dev) {
    uint8_t sb[512];
    if (WJZKernel_blk_read_dev(dev, 2, sb, 1) != 0) return 0;
    return sb[56] == 0x53 && sb[57] == 0xEF;
}

/* ISO9660 主卷描述符在 2048*16 字节, 即 512 字节扇区 64; 偏移 1 处 "CD001" */
static int vio_is_iso(int dev) {
    uint8_t pvd[512];
    if (WJZKernel_blk_read_dev(dev, 64, pvd, 1) != 0) return 0;
    return memcmp(pvd + 1, "CD001", 5) == 0;
}

int WJZKernel_virtio_blk_init(void) {
    if (g_vio_count > 0) return 0;

    struct vio_scan_ctx sc = { 0 };
    WJZKernel_pci_scan(vio_scan_cb, &sc);
    if (g_vio_count == 0) return -1;

    g_data = g_boot = -1;
    for (int i = 0; i < g_vio_count; i++) {
        if (g_data < 0 && vio_is_ext2(i)) g_data = i;
        if (g_boot < 0 && vio_is_iso(i)) g_boot = i;
    }

    /* 默认盘: 有 ext2 就用数据盘; 否则第一块 (老的单 ISO 启动场景) */
    g_cur = (g_data >= 0) ? g_data : 0;
    return 0;
}

uint64_t WJZKernel_blk_io_errors(void) {
    uint64_t n = 0;
    for (int i = 0; i < g_vio_count; i++) n += g_vio[i].io_errors;
    return n;
}
