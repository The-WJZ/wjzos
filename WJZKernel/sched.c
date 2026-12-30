/*
 * sched.c — WJZOS 调度器
 *
 * 切换机制: 中断/系统调用入口把当前寄存器帧的 rsp 交给 sched_switch(),
 * 它把 rsp 存进当前任务, 再返回下一个任务保存的 rsp。boot.S 的出栈 +
 * iretq 代码接着从那个 rsp 恢复 —— 一次上下文切换就完成了。
 *
 * 这样只有一种"现场格式" (中断帧), 抢占、yield、退出、首次进入用户态
 * 全走同一条路径。
 */

#include "WJZKernel.h"
#include <stdint.h>

/* ═══════════════════════════════════════════════════════════════
 *  调度器状态
 * ═══════════════════════════════════════════════════════════════ */

#define NUM_QUEUES 32

/* 每个任务连续跑几个 tick 才让出 CPU (100Hz -> 2 tick = 20ms) */
#define QUANTUM_TICKS 2

/* 当前任务 (task.c 定义) */
extern WJZKernel_task_t *g_current;

static struct {
    WJZKernel_task_t *head[NUM_QUEUES];
    WJZKernel_task_t *tail[NUM_QUEUES];
    int current_level;
    uint64_t time_slice_ns[NUM_QUEUES];
} sched;

static uint64_t g_tick_count = 0;
static volatile int g_need_resched = 0;
static int g_ticks_since_switch = 0;
static int g_in_switch = 0;            /* 防重入: switch 内部不要再 switch */
static uint64_t g_current_cr3 = 0;

/* SYSCALL 入口用: 当前任务内核栈顶 / 临时存用户 RSP (boot.S 引用) */
uint64_t wjz_syscall_rsp0 = 0;
uint64_t wjz_syscall_user_rsp = 0;

extern void syscall64_entry(void);

static inline void wrmsr(uint32_t msr, uint64_t val) {
    uint32_t lo = (uint32_t)val, hi = (uint32_t)(val >> 32);
    __asm__ volatile("wrmsr" : : "c"(msr), "a"(lo), "d"(hi));
}
static inline uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}
static inline void fxsave64(void *p) { __asm__ volatile("fxsave64 (%0)" : : "r"(p) : "memory"); }
static inline void fxrstor64(void *p) { __asm__ volatile("fxrstor64 (%0)" : : "r"(p) : "memory"); }

/* 打开 SYSCALL 指令: EFER.SCE + LSTAR + STAR (kernel CS=0x08, SS=0x10)
 * + FMASK (入口清 IF, 防止换栈前被中断打断)。 */
static void syscall_msr_init(void) {
    wrmsr(0xC0000080, rdmsr(0xC0000080) | (1ULL << 0));   /* EFER.SCE */
    wrmsr(0xC0000081, (uint64_t)0x08 << 32);               /* STAR: kernel CS */
    wrmsr(0xC0000082, (uint64_t)(uintptr_t)&syscall64_entry); /* LSTAR */
    wrmsr(0xC0000084, 0x200);                              /* FMASK: clear IF */
}

void WJZKernel_sched_init(void) {
    for (int i = 0; i < NUM_QUEUES; i++) {
        sched.head[i] = NULL;
        sched.tail[i] = NULL;
        /* 1ms ~ 190ms, 仅用于 cpu_time 统计 */
        sched.time_slice_ns[i] = (1 + i * 6) * 1000000ULL;
    }
    sched.current_level = 0;
    g_current_cr3 = WJZKernel_cpu_kernel_cr3();
    syscall_msr_init();
}

/* ═══════════════════════════════════════════════════════════════
 *  队列操作
 * ═══════════════════════════════════════════════════════════════ */

static void queue_push(WJZKernel_task_t *task) {
    int p = task->priority;
    if (p < 0 || p >= NUM_QUEUES) p = NUM_QUEUES - 1;

    task->sched_next = NULL;
    task->sched_state = WJZKERNEL_TASK_READY;

    if (!sched.tail[p]) {
        sched.head[p] = task;
        sched.tail[p] = task;
    } else {
        sched.tail[p]->sched_next = task;
        sched.tail[p] = task;
    }
}

static void queue_remove(WJZKernel_task_t *task) {
    int p = task->priority;
    if (p < 0 || p >= NUM_QUEUES) return;

    WJZKernel_task_t **pp = &sched.head[p];
    while (*pp && *pp != task) pp = &(*pp)->sched_next;
    if (*pp) {
        *pp = task->sched_next;
        if (sched.tail[p] == task)
            sched.tail[p] = (sched.head[p] == NULL) ? NULL : NULL;
        /* 尾巴可能不再是最末元素: 重新找一遍 */
        WJZKernel_task_t *t = sched.head[p];
        sched.tail[p] = NULL;
        while (t) { sched.tail[p] = t; t = t->sched_next; }
    }
    task->sched_next = NULL;
}

void WJZKernel_sched_add(WJZKernel_task_t *task) {
    if (!task) return;
    if (task->sched_state == WJZKERNEL_TASK_READY) return;   /* 已在队列 */
    if (task->state == WJZKERNEL_TASK_ZOMBIE ||
        task->state == WJZKERNEL_TASK_DEAD) return;

    /* 不能再按 sched_state == RUNNING 拒绝入队: 一个任务让出 CPU 后
     * sched_state 会一直停在 RUNNING, 别人把它唤醒时 sched_add 就会
     * 静默丢弃这次唤醒 —— 现象是父进程永远等不到子进程退出, 系统
     * 卡在 idle 的 hlt 上。是否"正在运行"只看 state。 */
    queue_push(task);
}

void WJZKernel_sched_remove(WJZKernel_task_t *task) {
    if (!task) return;
    queue_remove(task);
    task->sched_state = WJZKERNEL_TASK_BLOCKED;
}

WJZKernel_task_t *WJZKernel_sched_next(void) {
    for (int i = 0; i < NUM_QUEUES; i++) {
        WJZKernel_task_t *task = sched.head[i];
        if (!task) continue;
        sched.head[i] = task->sched_next;
        if (!sched.head[i]) sched.tail[i] = NULL;
        task->sched_next = NULL;

        /* 已退出/已回收的任务绝不能重新得到 CPU */
        if (task->state == WJZKERNEL_TASK_ZOMBIE ||
            task->state == WJZKERNEL_TASK_DEAD) {
            task->sched_state = WJZKERNEL_TASK_DEAD;
            i--;                      /* 继续看这一级队列 */
            continue;
        }

        task->sched_state = WJZKERNEL_TASK_RUNNING;
        return task;
    }
    return NULL;
}

int WJZKernel_sched_idle_ready(void) {
    for (int i = 0; i < NUM_QUEUES; i++)
        if (sched.head[i]) return 1;
    return 0;
}

void WJZKernel_sched_need_resched(void) {
    g_need_resched = 1;
}

int WJZKernel_sched_resched_pending(void) {
    return g_need_resched;
}

/* ═══════════════════════════════════════════════════════════════
 *  切换
 * ═══════════════════════════════════════════════════════════════ */

uint64_t WJZKernel_sched_switch(uint64_t rsp) {
    if (g_in_switch) return rsp;      /* 已经在切, 不要递归 */
    g_in_switch = 1;
    g_need_resched = 0;

    WJZKernel_task_t *prev = g_current;
    if (prev) {
        /* 内核本身用 -mno-sse 编译; 但用户态 CPython 大量用 XMM,
         * 必须每个任务独立保存, 否则切去桌面/壳再切回来 XMM 全乱。 */
        fxsave64(prev->fpu_state);
        prev->kstack_rsp = rsp;
        if (prev->state == WJZKERNEL_TASK_RUNNING) {
            queue_push(prev);         /* 让出后仍是可运行的 */
        } else {
            prev->sched_state = WJZKERNEL_TASK_BLOCKED;
        }
    }

    WJZKernel_task_t *next = WJZKernel_sched_next();

    while (!next) {
        /* 一个可运行的都没有: 开中断待命, 等定时器/键盘把谁唤醒 */
        __asm__ volatile("sti; hlt; cli");
        next = WJZKernel_sched_next();
    }

    g_current = next;
    next->state = WJZKERNEL_TASK_RUNNING;
    g_ticks_since_switch = 0;

    if (next->vmm && next->vmm->pml4) {
        uint64_t cr3 = (uint64_t)(uintptr_t)next->vmm->pml4;
        if (cr3 != g_current_cr3) {
            g_current_cr3 = cr3;
            WJZKernel_cpu_set_cr3(cr3);
        }
    } else {
        uint64_t cr3 = WJZKernel_cpu_kernel_cr3();
        if (cr3 != g_current_cr3) {
            g_current_cr3 = cr3;
            WJZKernel_cpu_set_cr3(cr3);
        }
    }

    /* 下一个从环 3 进来的中断用它的内核栈; SYSCALL 也从这里换栈 */
    if (next->kstack_top)
        WJZKernel_tss_set_rsp0(next->kstack_top);
    wjz_syscall_rsp0 = next->kstack_top;

    /* Linux TLS: FS base 是 MSR, 不随 CR3 切换, 必须手动换 */
    wrmsr(0xC0000100, next->fs_base);

    /* 恢复下一个任务的 x87/SSE 现场 */
    fxrstor64(next->fpu_state);

    uint64_t next_rsp = next->kstack_rsp;
    if (next_rsp == 0) {
        /* 没有保存的现场 —— 只可能是内核任务还没被切走过, 不该发生 */
        next_rsp = rsp;
    }

    g_in_switch = 0;
    return next_rsp;
}

void WJZKernel_sched_yield(void) {
    /* 借一次时钟中断进来, 由中断返回路径完成切换。
     * 用户态和内核态都能触发 (int 不受 IF 影响)。
     *
     * 必须自己挂上调度请求: 时钟 tick 只抢占用户任务, 内核任务主动
     * 让出时 (wait_all) 没人会替它置标志 —— 少了这一行, int 0x20
     * 返回同一帧, 调用方在循环里空转, 用户任务永远不会被切上来。 */
    g_need_resched = 1;
    __asm__ volatile("int $0x20");
}

/* ═══════════════════════════════════════════════════════════════
 *  时钟中断
 * ═══════════════════════════════════════════════════════════════ */

void WJZKernel_sched_tick(void) {
    g_tick_count++;

    WJZKernel_task_t *cur = g_current;
    if (!cur) return;

    cur->cpu_time_ns += 10000000ULL;   /* 100Hz: 10ms/tick */

    /* 只抢占用户任务。内核态代码可能正持着 VFS/控制台的内部状态,
     * 在里面切走会让下次切回来时看到半截数据; 内核任务改成主动让出
     * (阻塞等待时 switch)。
     * 之前的实现在中断里调用 yield -> 又触发一次 int 0x20 -> 无限
     * 递归, 现在抢占只置标志, 真正切换在中断返回前做, 不会重入。 */
    if (!cur->is_user) return;
    if (cur->state != WJZKERNEL_TASK_RUNNING) return;
    if (!WJZKernel_sched_idle_ready()) return;   /* 没别人可跑就不切 */

    if (++g_ticks_since_switch >= QUANTUM_TICKS) {
        g_ticks_since_switch = 0;
        g_need_resched = 1;
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  idle
 * ═══════════════════════════════════════════════════════════════ */

void WJZKernel_sched_run(void) {
    /* 现在只有在"完全没有任务"时才会走到这里 (正常启动流程里 shell
     * 自己就是 0 号任务, 不会进来)。留着当兜底 idle。 */
    for (;;) {
        if (WJZKernel_sched_idle_ready()) {
            WJZKernel_sched_yield();
            continue;
        }
        __asm__ volatile("sti; hlt; cli");
    }
}
