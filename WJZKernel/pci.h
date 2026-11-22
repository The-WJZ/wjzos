/*
 * pci.h — PCI 配置空间访问与设备枚举
 */

#ifndef WJZKERNEL_PCI_H
#define WJZKERNEL_PCI_H

#include <stdint.h>

typedef struct {
    uint8_t  bus;
    uint8_t  dev;
    uint8_t  func;
    uint16_t vendor;
    uint16_t device;
    uint8_t  class_code;
    uint8_t  subclass;
    uint8_t  irq;
    uint32_t bar[6];
} WJZKernel_pci_dev_t;

uint32_t WJZKernel_pci_read32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off);
void     WJZKernel_pci_write32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off,
                               uint32_t val);
uint16_t WJZKernel_pci_read16(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off);
uint8_t  WJZKernel_pci_read8(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off);

/* 按类/子类找一个设备; 找到返回 0, 否则 -1 */
int WJZKernel_pci_find(uint8_t class_code, uint8_t subclass,
                       WJZKernel_pci_dev_t *out);

/* 打开设备的 IO / MMIO / bus-master 位 */
void WJZKernel_pci_enable(WJZKernel_pci_dev_t *dev, int io, int mem, int bus_master);

/* 全总线扫描 (含 PCI 桥后面的次级总线)。cb 返回非 0 时提前结束。
 * 返回 0 表示扫描完成。 */
int WJZKernel_pci_scan(int (*cb)(WJZKernel_pci_dev_t *dev, void *ctx), void *ctx);

#endif
