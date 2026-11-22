/*
 * idt.c — IDT、中断分发、8259 PIC、IRQ 注册
 *
 * 中断帧布局必须与 boot.S 里 isr_common 的 push 顺序严格对应:
 * isr_common 依次 push rax,rbx,rcx,rdx,rsi,rdi,rbp,r8..r15,
 * 所以栈上从低地址到高地址是 r15,r14,...,r8,rbp,rdi,rsi,rdx,rcx,rbx,rax,
 * 再往上是各 vector stub 压入的 int_no / error_code,
 * 最后是 CPU 压入的 iretq 帧 (rip,cs,rflags,rsp,ss)。
 *
 * 注意: boot.S 的 syscall_entry 只压 15 个通用寄存器, 没有 int_no /
 * error_code, 因此 syscall_handler(uint64_t *) 的索引与此处不同。
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

typedef struct {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t int_no, error_code;
    uint64_t rip, cs, rflags, rsp, ss;
} WJZKernel_irq_frame_t;

/* 由 boot.S 提供 */
extern void *isr_stub_table[256];
extern void syscall_entry(void);

/* ── IDT ─────────────────────────────────────────────────────── */

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t zero;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static struct idt_entry g_idt[256];
static struct idt_ptr   g_idtp;

/* ── 8259 PIC ────────────────────────────────────────────────── */

#define PIC1_CMD   0x20
#define PIC1_DATA  0x21
#define PIC2_CMD   0xA0
#define PIC2_DATA  0xA1
#define PIC_EOI    0x20

static void pic_init(void) {
    outb(PIC1_CMD,  0x11);   /* ICW1: 初始化 + 需要 ICW4 */
    io_wait();
    outb(PIC2_CMD,  0x11);
    io_wait();
    outb(PIC1_DATA, 0x20);   /* ICW2: 主片向量从 32 开始 */
    io_wait();
    outb(PIC2_DATA, 0x28);   /* ICW2: 从片向量从 40 开始 */
    io_wait();
    outb(PIC1_DATA, 0x04);   /* ICW3: 从片挂在 IRQ2 */
    io_wait();
    outb(PIC2_DATA, 0x02);
    io_wait();
    outb(PIC1_DATA, 0x01);   /* ICW4: 8086 模式 */
    io_wait();
    outb(PIC2_DATA, 0x01);
    io_wait();

    /* OCW1 中断屏蔽: 只放开 IRQ0(时钟) / IRQ1(键盘) 与 IRQ12(触摸)。
     * 未放开的线即使误触发也不会进来。 */
    outb(PIC1_DATA, 0xFC);   /* 11111100 -> bit0,bit1 放开 */
    outb(PIC2_DATA, 0xEF);   /* 11101111 -> bit4 放开 (= IRQ12) */
}

static void pic_eoi(int irq) {
    if (irq >= 8) outb(PIC2_CMD, PIC_EOI);
    outb(PIC1_CMD, PIC_EOI);
}

/* ── IRQ 分发表 ──────────────────────────────────────────────── */

typedef void (*WJZKernel_irq_handler_t)(void);

static WJZKernel_irq_handler_t g_irq_handlers[16];

void irq_register(int irq, void (*handler)(void)) {
    if (irq < 0 || irq >= 16) return;
    g_irq_handlers[irq] = handler;
}

/* ── IDT 填充 ────────────────────────────────────────────────── */

static void idt_set_gate(int n, uint64_t handler, uint8_t dpl) {
    g_idt[n].offset_low  = (uint16_t)(handler & 0xFFFF);
    g_idt[n].offset_mid  = (uint16_t)((handler >> 16) & 0xFFFF);
    g_idt[n].offset_high = (uint32_t)((handler >> 32) & 0xFFFFFFFF);
    g_idt[n].selector    = 0x08;              /* 内核代码段 (GDT[1]) */
    g_idt[n].ist         = 0;
    /* 0x8E = P=1, DPL=0, 64-bit interrupt gate;
     * dpl=3 时或上 0x60 得到 0xEE, 允许用户态触发 (int 0x80) */
    g_idt[n].type_attr   = (uint8_t)(0x8E | (dpl << 5));
    g_idt[n].zero        = 0;
}

void WJZKernel_idt_init(void) {
    memset(g_idt, 0, sizeof(g_idt));

    for (int i = 0; i < 256; i++)
        idt_set_gate(i, (uint64_t)(uintptr_t)isr_stub_table[i], 0);

    /* 系统调用走单独入口, 不走 isr_common */
    idt_set_gate(0x80, (uint64_t)(uintptr_t)syscall_entry, 3);

    g_idtp.limit = (uint16_t)(sizeof(g_idt) - 1);
    g_idtp.base  = (uint64_t)(uintptr_t)g_idt;
    __asm__ volatile("lidt %0" : : "m"(g_idtp));

    pic_init();
}

/* ── 中断分发 ────────────────────────────────────────────────── */

/* 中断嵌套深度。普通代码可以在里面用 WJZKernel_in_interrupt() 判断
 * 自己是否身处中断上下文, 决定能不能做那些会再触发中断的事。 */
static volatile int g_irq_depth = 0;

int WJZKernel_in_interrupt(void) {
    return g_irq_depth > 0;
}

uint64_t interrupt_handler(void *frame_ptr) {
    WJZKernel_irq_frame_t *f = (WJZKernel_irq_frame_t *)frame_ptr;
    if (!f) return (uint64_t)(uintptr_t)frame_ptr;

    g_irq_depth++;
    uint64_t n = f->int_no;

    if (n >= 32 && n < 48) {
        int irq = (int)(n - 32);
        if (g_irq_handlers[irq]) g_irq_handlers[irq]();
        pic_eoi(irq);
        g_irq_depth--;

        /* 抢占只在这里做: 处理完中断、发完 EOI、退出中断上下文之后。
         * 这时 irq_depth 已经归零, 切换后的新任务若再被中断, 嵌套
         * 计数是正确的。 */
        if (WJZKernel_sched_resched_pending()) {
            return WJZKernel_sched_switch((uint64_t)(uintptr_t)f);
        }
        return (uint64_t)(uintptr_t)frame_ptr;
    }

    /* ── CPU 异常 ──
     * 来自环 3 的异常 (cs&3==3) 只杀当前任务, 系统继续;
     * 来自内核的异常说明内核自己坏了, 打印现场后停机。 */
    int from_user = (f->cs & 3) == 3;

    if (from_user) {
        /* 报出 RIP/CR2 + 现场页表链: 只有"异常号 + 错误码"的话, 用户程序
         * 一小段汇编里出错根本没法定位。CR2 是出事的那个地址, RIP 是出事
         * 的那条指令, 下面四个值是 CPU 真正在用的那套页表里的各级表项 ——
         * 只要有一个和装载时打印的不一样, 就说明 CR3 或改表时机有问题。 */
        uint64_t cr2 = 0, cr3 = 0;
        if (n == 14) {
            __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
            __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
        }

        WJZKernel_console_printf("\n[内核] 用户程序异常 %lu (错误码 %lu) "
                                 "RIP=%lx CR2=%lx, 已终止\n",
                                 (unsigned long)n, (unsigned long)f->error_code,
                                 (unsigned long)f->rip, (unsigned long)cr2);

        if (n == 14 && cr3) {
            uint64_t *t = (uint64_t *)(uintptr_t)(cr3 & ~0xFFFULL);
            uint64_t e4 = t[(cr2 >> 39) & 0x1FF];
            uint64_t e3 = 0, e2 = 0, e1 = 0;
            if (e4 & 1) {
                t = (uint64_t *)(uintptr_t)(e4 & ~0xFFFULL);
                e3 = t[(cr2 >> 30) & 0x1FF];
            }
            if (e3 & 1) {
                t = (uint64_t *)(uintptr_t)(e3 & ~0xFFFULL);
                e2 = t[(cr2 >> 21) & 0x1FF];
            }
            if ((e2 & 1) && !(e2 & 0x80)) {
                t = (uint64_t *)(uintptr_t)(e2 & ~0xFFFULL);
                e1 = t[(cr2 >> 12) & 0x1FF];
            }
            WJZKernel_console_printf("        CR3=%lx pml4=%lx p4=%lx p3=%lx p2=%lx p1=%lx\n",
                                     (unsigned long)cr3,
                                     (unsigned long)(uintptr_t)(WJZKernel_task_current()
                                         && WJZKernel_task_current()->vmm
                                         ? WJZKernel_task_current()->vmm->pml4 : 0),
                                     (unsigned long)e4, (unsigned long)e3,
                                     (unsigned long)e2, (unsigned long)e1);
        }
        WJZKernel_task_t *t = WJZKernel_task_current();
        g_irq_depth--;

        if (t) {
            /* 从异常帧切走: 让出时不能把它再排回队列 */
            t->state = WJZKERNEL_TASK_ZOMBIE;
            t->exit_code = 128 + (int)n;
            /* 崩掉的子进程也要叫醒父进程, 不然 shell 会一直 BLOCKED */
            WJZKernel_task_notify_parent(t);
            uint64_t rsp = WJZKernel_sched_switch((uint64_t)(uintptr_t)f);
            return rsp;   /* 正常情况不会回到这里 */
        }
        return (uint64_t)(uintptr_t)frame_ptr;
    }

    WJZKernel_console_printf("\n[内核] 内核异常 %lu 错误码 %lu RIP=%lx\n"
                             "        系统已停止 (需重启)\n",
                             (unsigned long)n, (unsigned long)f->error_code,
                             (unsigned long)f->rip);
    g_irq_depth--;
    for (;;) __asm__ volatile("cli; hlt");
}
