/*
 * timer.c — PIT 时钟、单调/实时时钟、睡眠、电源动作
 *
 * 单调时钟由 PIT 通道 0 的 IRQ0 驱动 (100Hz), 因此精度为 10ms。
 * 若 PIT 尚未初始化则 monotonic 读数恒为 0, sleep 会退化为忙等,
 * 以避免永久死循环。
 */

#include "WJZKernel.h"
#include <stdint.h>

#define PIT_CH0_PORT 0x40
#define PIT_CMD_PORT 0x43
#define PIT_INPUT_HZ 1193182u      /* 11.93182 MHz */
#define TIMER_HZ     100u

static volatile uint64_t g_ticks = 0;
static volatile uint64_t g_ns_per_tick = 0;   /* 0 = PIT 尚未启动 */
static volatile int      g_timer_running = 0;

/* IRQ0 */
static void timer_isr(void) {
    g_ticks++;
    WJZKernel_timer_fire();      /* 检查到期的一次性定时器 */
    WJZKernel_sched_tick();      /* 推进调度器的 tick 计数与 CPU 时间统计 */
}

void WJZKernel_timer_init(void) {
    uint32_t divisor = PIT_INPUT_HZ / TIMER_HZ;
    if (divisor == 0) divisor = 1;
    if (divisor > 0xFFFF) divisor = 0xFFFF;

    outb(PIT_CMD_PORT, 0x36);                 /* ch0, lo/hi, mode3, binary */
    io_wait();
    outb(PIT_CH0_PORT, (uint8_t)(divisor & 0xFF));
    io_wait();
    outb(PIT_CH0_PORT, (uint8_t)((divisor >> 8) & 0xFF));
    io_wait();

    g_ns_per_tick   = 1000000000ULL / TIMER_HZ;
    g_timer_running = 1;

    irq_register(0, timer_isr);

    /* 打开中断: 调度循环和阻塞等待都依赖它 */
    __asm__ volatile("sti");
}

uint64_t WJZKernel_timer_monotonic_ns(void) {
    if (!g_timer_running) return 0;
    return g_ticks * g_ns_per_tick;
}

uint64_t WJZKernel_timer_monotonic_sec(void) {
    if (!g_timer_running) return 0;
    return g_ticks / TIMER_HZ;
}

/* ── 实时时钟 (CMOS/RTC) ────────────────────────────────────── */

static uint8_t cmos_read(uint8_t reg) {
    outb(0x70, reg);
    return inb(0x71);
}

static uint8_t bcd_to_bin(uint8_t v) {
    return (uint8_t)(((v >> 4) * 10) + (v & 0x0F));
}

/* 1970-01-01 起的天数 (Howard Hinnant 的 civil 算法) */
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
    y -= (m <= 2);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (unsigned)((153 * ((int)m + (m > 2 ? -3 : 9)) + 2) / 5) + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

void WJZKernel_timer_realtime(struct timespec *ts) {
    if (!ts) return;

    uint8_t sec  = cmos_read(0x00);
    uint8_t min  = cmos_read(0x02);
    uint8_t hour = cmos_read(0x04);
    uint8_t day  = cmos_read(0x07);
    uint8_t mon  = cmos_read(0x08);
    uint8_t year = cmos_read(0x09);

    /* CMOS 默认是 BCD 模式 (来自 BIOS) */
    sec  = bcd_to_bin(sec);
    min  = bcd_to_bin(min);
    hour = bcd_to_bin(hour);
    day  = bcd_to_bin(day);
    mon  = bcd_to_bin(mon);
    year = bcd_to_bin(year);

    int64_t y = 2000 + (int64_t)year;
    if (mon < 1) mon = 1;
    if (mon > 12) mon = 12;
    if (day < 1) day = 1;
    if (hour > 23) hour = 0;
    if (min > 59) min = 0;
    if (sec > 59) sec = 0;

    int64_t days = days_from_civil(y, mon, day);
    int64_t total = days * 86400 + (int64_t)hour * 3600
                  + (int64_t)min * 60 + (int64_t)sec;

    ts->tv_sec  = (time_t)total;
    ts->tv_nsec = 0;
}

/* ── 睡眠 ───────────────────────────────────────────────────── */

void WJZKernel_timer_sleep_ns(uint64_t ns) {
    if (!g_timer_running) {
        /* PIT 未启动: 退化为短忙等, 绝不能死循环 */
        uint64_t spins = ns / 1000 + 1;
        if (spins > 100000000ULL) spins = 100000000ULL;
        while (spins--) __asm__ volatile("pause");
        return;
    }

    uint64_t flags;
    __asm__ volatile("pushfq; popq %0" : "=r"(flags) :: "memory");
    uint64_t deadline = WJZKernel_timer_monotonic_ns() + ns;
    if (flags & (1ULL << 9)) {
        /* 原中断是开的: 用 sti; hlt 等下一拍, 绝不能加 cli 返回,
         * 否则中断永久关闭 -> g_ticks 不再前进 -> 后续所有网络超时死循环。 */
        while (WJZKernel_timer_monotonic_ns() < deadline)
            __asm__ volatile("sti; hlt");
    } else if (!WJZKernel_in_interrupt()) {
        /* 系统调用入口会关中断: 用户进程在 HTTP / 网络等待里调用本函数时,
         * 若也做忙等会因 g_ticks 不前进而死循环，且桌面壳无法获得 CPU。
         * 这里临时开中断 + hlt，让时钟推进并允许定时器抢占让桌面继续合成；
         * 退出时恢复调用方的关中断状态。 */
        while (WJZKernel_timer_monotonic_ns() < deadline)
            __asm__ volatile("sti; hlt; cli");
    } else {
        /* 真在中断上下文里: 不能开中断, 退化有界忙等 */
        uint64_t spins = ns / 1000 + 1;
        if (spins > 100000000ULL) spins = 100000000ULL;
        while (spins-- && WJZKernel_timer_monotonic_ns() < deadline)
            __asm__ volatile("pause");
    }
}

void WJZKernel_timer_sleep_ms(uint64_t ms) {
    WJZKernel_timer_sleep_ns(ms * 1000000ULL);
}

/* ── 一次性/周期定时器 ──────────────────────────────────────── */

#define TIMER_SLOTS 32

typedef struct {
    int                 active;
    uint32_t            id;
    uint64_t            interval_ns;
    uint64_t            deadline_ns;
    WJZKernel_timer_cb  cb;
    void               *userdata;
} timer_slot_t;

static timer_slot_t g_timers[TIMER_SLOTS];
static uint32_t     g_next_timer_id = 1;

uint32_t WJZKernel_timer_add(uint64_t interval_ns, WJZKernel_timer_cb cb, void *userdata) {
    if (!cb || interval_ns == 0) return 0;
    for (int i = 0; i < TIMER_SLOTS; i++) {
        if (g_timers[i].active) continue;
        g_timers[i].active      = 1;
        g_timers[i].id          = g_next_timer_id++;
        g_timers[i].interval_ns = interval_ns;
        g_timers[i].deadline_ns = WJZKernel_timer_monotonic_ns() + interval_ns;
        g_timers[i].cb          = cb;
        g_timers[i].userdata    = userdata;
        return g_timers[i].id;
    }
    return 0;
}

void WJZKernel_timer_remove(uint32_t id) {
    if (id == 0) return;
    for (int i = 0; i < TIMER_SLOTS; i++) {
        if (g_timers[i].active && g_timers[i].id == id) {
            g_timers[i].active = 0;
            return;
        }
    }
}

/* 由时钟中断驱动, 每 tick 检查一次到期定时器 */
void WJZKernel_timer_fire(void) {
    if (!g_timer_running) return;
    uint64_t now = WJZKernel_timer_monotonic_ns();
    for (int i = 0; i < TIMER_SLOTS; i++) {
        if (!g_timers[i].active || now < g_timers[i].deadline_ns) continue;
        WJZKernel_timer_cb cb = g_timers[i].cb;
        void *ud = g_timers[i].userdata;
        /* 一次性; 需要周期性的调用方应在回调里重新 add */
        g_timers[i].active = 0;
        cb(ud);
    }
}

/* ── 电源 ───────────────────────────────────────────────────── */

/* 三重故障复位：装一个 limit=0 的 IDT, 再 int3 -> #GP(找不到门) ->
 * 双故障 -> CPU 自己复位。这是 x86 上唯一不依赖固件、芯片组或 8042 配合的
 * 复位手段, 作为所有软复位回退的最后一级。 */
typedef struct {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed)) wjz_idtr_t;

static void power_triple_fault(void) {
    wjz_idtr_t null_idt;
    null_idt.limit = 0;
    null_idt.base  = 0;
    __asm__ volatile("lidt %0" :: "m"(null_idt));
    __asm__ volatile("int3");
    for (;;) __asm__ volatile("hlt");
}

/* 限时等 8042 输入缓冲清空。
 * 端口不存在时 inb(0x64) 返回 0xFF, 而 0xFF & 0x02 恒为真 —— 原来那句
 * `while (inb(0x64) & 0x02)` 会把机器钉死在这里（cli 之后连中断都没有,
 * 看起来就是"输入 reboot 卡死"）。所以这里必须有上限, 并且把 0xFF 当成
 * "没有控制器"直接放弃。返回 1 = 控制器可用且缓冲已空。 */
static int power_wait_8042(void) {
    for (int i = 0; i < 200000; i++) {
        unsigned char st = inb(0x64);
        if (st == 0xFF) return 0;          /* 端口无响应 */
        if (!(st & 0x02)) return 1;        /* IBF 已清空 */
        __asm__ volatile("pause");
    }
    return 0;                              /* 一直忙, 当它不可用 */
}

static void power_pause_loop(int n) {
    while (n-- > 0) __asm__ volatile("pause");
}

int WJZKernel_power_action(int action) {
    switch (action) {
    case WJZKERNEL_POWER_POWEROFF:
        /* ACPI: PM1a_CNT 写 SLP_TYP=S5 | SLP_EN。
         * QEMU/Bochs 的 ACPI PM base 默认 0x604 (port 0x600+)。
         * 先关中断再无限停机, 保证不会继续执行。 */
        __asm__ volatile("cli");
        outw(0x604, 0x2000);    /* 老机器 / 无 ACPI 时的回退 */
        outw(0xB004, 0x2000);   /* Bochs/QEMU 旧版 ACPI shutdown */
        outw(0x600, 0x3000);    /* QEMU ACPI: SLP_TYP=S5 */
        outw(0x604, 0x2000);
        for (;;) __asm__ volatile("hlt");
        break;

    case WJZKERNEL_POWER_REBOOT:
        __asm__ volatile("cli");

        /* 1) 8042 复位脉冲。只有控制器真的应答才发, 否则跳过。 */
        if (power_wait_8042()) {
            outb(0x64, 0xFE);
            power_pause_loop(200000);
        }

        /* 2) PCI 复位控制寄存器 (ICH/Q35 等): 先 0x02 再 0x06 */
        if (power_wait_8042()) {         /* 顺手把 0xD1/0x60 的旧路子补完 */
            outb(0x64, 0xD1);
            power_pause_loop(1000);
            outb(0x60, 0xFE);
            power_pause_loop(200000);
        }
        outb(0xCF9, 0x02);
        power_pause_loop(200000);
        outb(0xCF9, 0x06);
        power_pause_loop(200000);

        /* 3) 还活着就三重故障, 这条在 QEMU 和真机上都会真的复位 */
        power_triple_fault();
        break;

    case WJZKERNEL_POWER_SUSPEND:
        /* 骨架阶段不支持 S3: 返回未实现, 由调用方降级处理 */
        return WJZKERNEL_ERR_NOSYS;

    default:
        return WJZKERNEL_ERR_INVAL;
    }
    return WJZKERNEL_OK;
}
