/*
 * pci.c — PCI 配置空间访问 (机制 #1: 0xCF8/0xCFC)
 *
 * 只扫 bus 0 —— QEMU 的 PC 机器上板载网卡都在 bus 0, 扫全部 256 条总线
 * 要 6 万多次端口读写, 开机时间会明显变长。
 */

#include "WJZKernel.h"
#include "pci.h"
#include "string.h"     /* memset */

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

uint32_t WJZKernel_pci_read32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off) {
    uint32_t addr = 0x80000000u
                  | ((uint32_t)bus  << 16)
                  | ((uint32_t)dev  << 11)
                  | ((uint32_t)func << 8)
                  | ((uint32_t)off & 0xFC);
    outl(PCI_CONFIG_ADDR, addr);
    return inl(PCI_CONFIG_DATA);
}

void WJZKernel_pci_write32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off,
                           uint32_t val) {
    uint32_t addr = 0x80000000u
                  | ((uint32_t)bus  << 16)
                  | ((uint32_t)dev  << 11)
                  | ((uint32_t)func << 8)
                  | ((uint32_t)off & 0xFC);
    outl(PCI_CONFIG_ADDR, addr);
    outl(PCI_CONFIG_DATA, val);
}

uint16_t WJZKernel_pci_read16(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off) {
    uint32_t v = WJZKernel_pci_read32(bus, dev, func, (uint8_t)(off & 0xFC));
    return (uint16_t)((v >> ((off & 2) * 8)) & 0xFFFF);
}

uint8_t WJZKernel_pci_read8(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off) {
    uint32_t v = WJZKernel_pci_read32(bus, dev, func, (uint8_t)(off & 0xFC));
    return (uint8_t)((v >> ((off & 3) * 8)) & 0xFF);
}

static void fill_dev(WJZKernel_pci_dev_t *d) {
    d->vendor    = WJZKernel_pci_read16(d->bus, d->dev, d->func, 0x00);
    d->device    = WJZKernel_pci_read16(d->bus, d->dev, d->func, 0x02);
    uint32_t cls = WJZKernel_pci_read32(d->bus, d->dev, d->func, 0x08);
    d->class_code = (uint8_t)(cls >> 24);
    d->subclass   = (uint8_t)(cls >> 16);
    d->irq        = WJZKernel_pci_read8(d->bus, d->dev, d->func, 0x3C);
    for (int i = 0; i < 6; i++)
        d->bar[i] = WJZKernel_pci_read32(d->bus, d->dev, d->func,
                                         (uint8_t)(0x10 + i * 4));
}

int WJZKernel_pci_find(uint8_t class_code, uint8_t subclass,
                       WJZKernel_pci_dev_t *out) {
    for (uint16_t dev = 0; dev < 32; dev++) {
        for (uint16_t func = 0; func < 8; func++) {
            uint32_t id = WJZKernel_pci_read32(0, (uint8_t)dev, (uint8_t)func, 0);
            if ((id & 0xFFFF) == 0xFFFF) {
                if (func == 0) break;       /* 设备不存在, 不扫功能号 */
                continue;
            }
            uint32_t cls = WJZKernel_pci_read32(0, (uint8_t)dev, (uint8_t)func, 8);
            if ((uint8_t)(cls >> 24) == class_code &&
                (uint8_t)(cls >> 16) == subclass) {
                out->bus = 0;
                out->dev = (uint8_t)dev;
                out->func = (uint8_t)func;
                fill_dev(out);
                return 0;
            }
            /* 单功能设备只查 func 0 */
            uint8_t hdr = WJZKernel_pci_read8(0, (uint8_t)dev, (uint8_t)func, 0x0E);
            if (func == 0 && !(hdr & 0x80)) break;
        }
    }
    return -1;
}

/* ═══════════════════════════════════════════════════════════════
 *  全总线扫描
 *
 *  以前只扫 bus 0, 因为 QEMU 的板载网卡都在那里。真机上常见的情况是
 *  网卡挂在 PCIe 根端口后面的 bus 1/2 上 (笔记本尤其如此) —— 只扫
 *  bus 0 会直接"看不到网卡"。这里从 bus 0 出发, 遇到 PCI-to-PCI 桥
 *  就递归进它的 secondary bus (深度上限 8, 防止死循环)。
 * ═══════════════════════════════════════════════════════════════ */

static int scan_bus(uint8_t bus, int (*cb)(WJZKernel_pci_dev_t *, void *),
                    void *ctx, int depth) {
    if (depth > 8) return 0;

    for (int dev = 0; dev < 32; dev++) {
        for (int func = 0; func < 8; func++) {
            uint32_t id = WJZKernel_pci_read32(bus, (uint8_t)dev, (uint8_t)func, 0);
            if ((id & 0xFFFF) == 0xFFFF) {
                if (func == 0) break;
                continue;
            }

            WJZKernel_pci_dev_t d;
            memset(&d, 0, sizeof(d));
            d.bus = bus;
            d.dev = (uint8_t)dev;
            d.func = (uint8_t)func;
            fill_dev(&d);

            if (cb && cb(&d, ctx) != 0) return 1;

            /* PCI-to-PCI 桥: class 0x06 subclass 0x04, secondary bus @0x19 */
            if (d.class_code == 0x06 && d.subclass == 0x04) {
                uint8_t sec = WJZKernel_pci_read8(bus, (uint8_t)dev, (uint8_t)func, 0x19);
                if (sec && sec != bus) scan_bus(sec, cb, ctx, depth + 1);
            }

            uint8_t hdr = WJZKernel_pci_read8(bus, (uint8_t)dev, (uint8_t)func, 0x0E);
            if (func == 0 && !(hdr & 0x80)) break;
        }
    }
    return 0;
}

int WJZKernel_pci_scan(int (*cb)(WJZKernel_pci_dev_t *, void *), void *ctx) {
    if (!cb) return -1;
    scan_bus(0, cb, ctx, 0);
    return 0;
}

void WJZKernel_pci_enable(WJZKernel_pci_dev_t *dev, int io, int mem, int bus_master) {
    uint16_t cmd = WJZKernel_pci_read16(dev->bus, dev->dev, dev->func, 0x04);
    if (io)         cmd |= 0x0001;
    if (mem)        cmd |= 0x0002;
    if (bus_master) cmd |= 0x0004;
    /* 写整个 32 位: 高 16 位是状态寄存器, 读-改-写回去容易把 W1C 位写掉,
     * 所以只把命令字放低 16 位, 高 16 位写 0 (只读状态位, 写 0 无副作用) */
    WJZKernel_pci_write32(dev->bus, dev->dev, dev->func, 0x04, (uint32_t)cmd);
}
