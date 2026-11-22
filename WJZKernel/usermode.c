/*
 * usermode.c — 把用户程序装进环 3 并启动
 *
 * 一个用户任务的诞生:
 *   1. task_create: 独立的 PML4 (共享内核 PML4[0]) + 用户栈 + 内核栈
 *   2. 把用户代码页映射到 WJZKERNEL_USER_CODE_BASE (PML4[1], 512GB)
 *   3. 在内核栈顶伪造一个"中断返回帧": iretq 一执行, CPU 就带着
 *      CS=0x1B / SS=0x23 落到环 3 的第一条指令
 *   4. 入调度队列, 等定时器或 yield 把它切上来
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

extern const char user_blob_start[], user_blob_end[], user_blob_tag[];
extern const char user_fault_start[], user_fault_end[];

#define PTE_PRESENT (1ULL << 0)
#define PTE_USER    (1ULL << 2)

/* ── 用户地址校验 (syscall 读用户指针时用) ───────────────────── */

static int user_addr_ok(WJZKernel_task_t *task, uint64_t va) {
    if (!task || !task->vmm || !task->vmm->pml4) return 0;

    uint64_t p4 = (va >> 39) & 0x1FF;
    uint64_t p3 = (va >> 30) & 0x1FF;
    uint64_t p2 = (va >> 21) & 0x1FF;
    uint64_t p1 = (va >> 12) & 0x1FF;

    uint64_t e4 = task->vmm->pml4[p4];
    if (!(e4 & PTE_PRESENT) || !(e4 & PTE_USER)) return 0;
    uint64_t *pdpt = (uint64_t *)(e4 & ~0xFFFULL);

    uint64_t e3 = pdpt[p3];
    if (!(e3 & PTE_PRESENT) || !(e3 & PTE_USER)) return 0;
    uint64_t *pd = (uint64_t *)(e3 & ~0xFFFULL);

    uint64_t e2 = pd[p2];
    if (!(e2 & PTE_PRESENT) || !(e2 & PTE_USER)) return 0;
    if (e2 & 0x80) return 1;                    /* 2MB 页 */

    uint64_t *pt = (uint64_t *)(e2 & ~0xFFFULL);
    uint64_t e1 = pt[p1];
    return (e1 & PTE_PRESENT) && (e1 & PTE_USER);
}

/* 校验 [uaddr, uaddr+len) 整段都落在用户已映射页里。
 *
 * 只校验首字节是不够的: 用户完全可以给一个"开头合法、跨页处越界"的
 * 缓冲区, 内核写到一半跌进别的进程/内核页。这里按页逐段确认, 并且先
 * 排除 uaddr+len 的回绕 (len 是用户给的, 0xFFFFFFFFFFFFFFFF 一加就绕回
 * 到内核区)。 */
int WJZKernel_user_range_ok(uint64_t uaddr, uint64_t len) {
    if (len == 0) return 1;
    if (uaddr + len < uaddr) return 0;              /* 回绕 */

    WJZKernel_task_t *task = WJZKernel_task_current();
    uint64_t page = uaddr & ~(uint64_t)(WJZKERNEL_PAGE_SIZE - 1);
    uint64_t end  = uaddr + len - 1;

    for (;;) {
        if (!user_addr_ok(task, page)) return 0;
        if (page >= end) break;
        uint64_t next = page + WJZKERNEL_PAGE_SIZE;
        if (next > end) break;
        page = next;
    }
    return 1;
}

/* 从用户缓冲"整段"读进内核 (严格版): 只要有一个字节不在合法页里就整体
 * 失败, 不做部分截断。写文件、装载 ELF 这类操作必须用这个 —— 截断着写
 * 会悄悄把半个文件写坏, 比直接报错更难查。 */
int WJZKernel_user_read_buf_strict(uint64_t uaddr, char *dst, int len) {
    if (!dst || len < 0) return -1;
    if (!WJZKernel_user_range_ok(uaddr, (uint64_t)len)) return -1;
    memcpy(dst, (const void *)(uintptr_t)uaddr, (size_t)len);
    return len;
}

/* 内核 → 用户 (syscall 回填数据的唯一安全出口) */
int WJZKernel_user_write_buf(uint64_t uaddr, const char *src, int len) {
    if (!src || len < 0) return -1;
    if (!WJZKernel_user_range_ok(uaddr, (uint64_t)len)) return -1;
    memcpy((void *)(uintptr_t)uaddr, src, (size_t)len);
    return len;
}

/* 按长度复制用户缓冲区 (write 的 count 语义)。
 * dst 必须能放下 len+1 字节 (末尾补 0)。
 *
 * 这里不能用"读到 0 为止"的字符串语义: 用户写 "A\n" 时第二个字节
 * 就是换行而不是 0, 会一路读到栈页边界, 然后被判成非法地址 —— 明明
 * 合法的 2 字节写入会整体失败。 */
int WJZKernel_user_read_buf(uint64_t uaddr, char *dst, int len) {
    if (!dst || len <= 0) return -1;

    WJZKernel_task_t *task = WJZKernel_task_current();
    int i = 0;

    while (i < len) {
        uint64_t va = uaddr + (uint64_t)i;
        if (!user_addr_ok(task, va)) break;
        dst[i] = *(const char *)(uintptr_t)va;
        i++;
    }
    dst[i] = 0;
    return i;
}

int WJZKernel_user_read_string(uint64_t uaddr, char *dst, int max) {
    if (!dst || max <= 1) return -1;

    WJZKernel_task_t *task = WJZKernel_task_current();
    int i = 0;

    while (i < max - 1) {
        uint64_t va = uaddr + (uint64_t)i;
        if (!user_addr_ok(task, va)) { dst[i] = 0; return -1; }

        char c = *(const char *)(uintptr_t)va;
        dst[i++] = c;
        if (c == 0) return i - 1;
    }
    dst[i] = 0;
    return i;
}

/* ── 帧构造 ─────────────────────────────────────────────────── */

/* 与 boot.S isr_common 的栈布局严格一致:
 *   低地址 [15 个通用寄存器][int_no][error_code][rip][cs][rflags][rsp][ss] 高地址 */
static void build_user_frame(WJZKernel_task_t *task) {
    uint64_t *sp = (uint64_t *)(uintptr_t)task->kstack_top;

    *--sp = 0x23;                       /* ss: 用户数据段 | RPL3 */
    *--sp = task->user_stack_top;       /* rsp */
    *--sp = 0x202;                      /* rflags: IF=1, bit1 恒 1 */
    *--sp = 0x1B;                       /* cs: 用户代码段 | RPL3 */
    *--sp = task->user_entry;           /* rip */
    *--sp = 0;                          /* error_code */
    *--sp = 0;                          /* int_no */
    for (int i = 0; i < 15; i++)
        *--sp = 0;                      /* rax..r15 */

    task->kstack_rsp = (uint64_t)(uintptr_t)sp;
}

/* ── 映射用户代码 ───────────────────────────────────────────── */

static int map_user_blob(WJZKernel_task_t *task, const void *blob,
                         uint64_t len, char tag, int tag_off) {
    uint64_t pages = (len + WJZKERNEL_PAGE_SIZE - 1) / WJZKERNEL_PAGE_SIZE;

    for (uint64_t i = 0; i < pages; i++) {
        void *page = WJZKernel_mm_alloc_pages(0);
        if (!page) return -1;
        memset(page, 0, WJZKERNEL_PAGE_SIZE);

        uint64_t off = i * WJZKERNEL_PAGE_SIZE;
        uint64_t n = len - off;
        if (n > WJZKERNEL_PAGE_SIZE) n = WJZKERNEL_PAGE_SIZE;
        memcpy(page, (const char *)blob + off, n);

        /* 每个任务打印不同的字符: 直接改物理页里的那个字节
         * (内核直映射, 虚拟 == 物理) */
        if (tag && (uint64_t)tag_off >= off && (uint64_t)tag_off < off + n)
            ((char *)page)[tag_off - off] = tag;

        if (WJZKernel_vmm_map(task->vmm, WJZKERNEL_USER_CODE_BASE + off,
                              (uint64_t)(uintptr_t)page, WJZKERNEL_PAGE_SIZE,
                              WJZKERNEL_PROT_READ | WJZKERNEL_PROT_EXEC | 0x100) != 0)
            return -1;
    }
    return 0;
}

/* ── 启动 ───────────────────────────────────────────────────── */

static WJZKernel_task_t *spawn(const char *name, const void *blob,
                               uint64_t len, char tag, int tag_off) {
    WJZKernel_task_t *task = WJZKernel_task_create(NULL, NULL, NULL);
    if (!task) return NULL;

    task->is_user = true;
    task->priority = 16;
    strncpy(task->name, name, sizeof(task->name) - 1);

    if (map_user_blob(task, blob, len, tag, tag_off) != 0) {
        WJZKernel_task_reap(task);
        return NULL;
    }

    task->user_entry = WJZKERNEL_USER_CODE_BASE;
    task->user_stack_top = task->stack_base;
    task->regs.rip = task->user_entry;
    task->regs.rsp = task->user_stack_top;
    task->regs.cs = 0x1B;
    task->regs.ss = 0x23;
    task->regs.rflags = 0x202;

    build_user_frame(task);
    WJZKernel_sched_add(task);
    return task;
}

WJZKernel_task_t *WJZKernel_user_spawn(const char *name, char tag) {
    uint64_t len = (uint64_t)(user_blob_end - user_blob_start);
    int tag_off = (int)(user_blob_tag - user_blob_start);
    return spawn(name, user_blob_start, len, tag, tag_off);
}

WJZKernel_task_t *WJZKernel_user_spawn_fault(const char *name) {
    uint64_t len = (uint64_t)(user_fault_end - user_fault_start);
    return spawn(name, user_fault_start, len, 0, 0);
}

void WJZKernel_user_demo(void) {
    WJZKernel_console_set_color(COL_LIGHTCYAN, 0);
    WJZKernel_console_puts("\n[演示] 启动 3 个环 3 用户任务\n");
    WJZKernel_console_set_color(COL_LIGHTGRAY, 0);
    WJZKernel_console_puts("       两个任务抢 CPU (只有定时器抢占才能交替),\n"
                           "       第三个故意写内核地址, 应当被缺页终止。\n\n");

    if (!WJZKernel_user_spawn("用户A", 'A') ||
        !WJZKernel_user_spawn("用户B", 'B') ||
        !WJZKernel_user_spawn_fault("用户C")) {
        WJZKernel_console_puts("[演示] 创建用户任务失败\n");
        return;
    }

    WJZKernel_task_wait_all();

    WJZKernel_console_puts("\n[演示] 全部用户任务已结束, 回到内核终端\n\n");
}
