/*
 * cpu.c — 特权级切换所需的最小 CPU 基础设施
 *
 * 目前只有一件事: 装 TSS。
 *
 * 为什么需要 TSS: 用户态 (环 3) 触发中断或 int 0x80 时, CPU 不能
 * 继续用用户栈 (它可能被用户程序改成任意值), 必须按 TSS.rsp0 切到
 * 内核栈。没有 TSS 就无法从环 3 进环 0, 用户程序一执行 int 就三重
 * 故障复位。
 *
 * TSS 描述符占 GDT 的两项 (索引 5/6, 选择子 0x28), 由 boot.S 预留。
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

/* 64 位 TSS 布局 (Intel SDM Vol.3 7.2.1), 共 104 字节 */
typedef struct {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} __attribute__((packed)) WJZKernel_tss_t;

extern uint64_t gdt[];
extern WJZKernel_tss_t tss;

/* GDT 里 TSS 描述符的选择子 */
#define TSS_SELECTOR 0x28

static void tss_descriptor(uint64_t base, uint32_t limit) {
    uint64_t low = 0;

    low |= (uint64_t)(limit & 0xFFFF);
    low |= (uint64_t)(base & 0xFFFF) << 16;
    low |= (uint64_t)((base >> 16) & 0xFF) << 32;
    low |= (uint64_t)0x89 << 40;                        /* P=1, DPL=0, 64 位可用 TSS */
    low |= (uint64_t)((limit >> 16) & 0x0F) << 48;
    low |= (uint64_t)((base >> 24) & 0xFF) << 56;

    gdt[5] = low;
    gdt[6] = base >> 32;
}

void WJZKernel_cpu_init(void) {
    memset(&tss, 0, sizeof(tss));
    tss.iomap_base = sizeof(tss);   /* >= limit 表示没有 I/O 位图 */

    tss_descriptor((uint64_t)(uintptr_t)&tss, (uint32_t)(sizeof(tss) - 1));

    /* TR 必须在 TSS 描述符写进 GDT 之后再加载 */
    __asm__ volatile("ltr %0" : : "r"((uint16_t)TSS_SELECTOR));
}

/* 每次切换任务都要更新: 下一个从环 3 进来的中断用哪个内核栈 */
void WJZKernel_tss_set_rsp0(uint64_t rsp0) {
    tss.rsp0 = rsp0;
}

/* 供 vmm_create 复制内核直映射项 */
uint64_t WJZKernel_kernel_pml4_entry0(void) {
    extern uint64_t pml4[];
    return pml4[0];
}

/* 内核自己的 PML4 (boot.S 中, 直映射 4GB) */
uint64_t WJZKernel_cpu_kernel_cr3(void) {
    extern uint64_t pml4[];
    return (uint64_t)(uintptr_t)pml4;
}

/* 切页表。CR3 里放的是物理地址, 这里物理地址 == 虚拟地址 (直映射)。 */
void WJZKernel_cpu_set_cr3(uint64_t pml4_phys) {
    if (pml4_phys)
        __asm__ volatile("mov %0, %%cr3" : : "r"(pml4_phys) : "memory");
}
