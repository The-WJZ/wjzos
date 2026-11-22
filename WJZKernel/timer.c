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

    uint64_t deadline = WJZKernel_timer_monotonic_ns() + ns;
    while (WJZKernel_timer_monotonic_ns() < deadline)
        __asm__ volatile("sti; hlt; cli");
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
        /* 键盘控制器复位脉冲 */
        while (inb(0x64) & 0x02) __asm__ volatile("pause");
        outb(0x64, 0xFE);
        /* 回退: 8042 / 端口 0xCF9 */
        outb(0x64, 0xD1);
        outb(0x60, 0xFE);
        outb(0xCF9, 0x06);
        for (;;) __asm__ volatile("hlt");
        break;

    case WJZKERNEL_POWER_SUSPEND:
        /* 骨架阶段不支持 S3: 返回未实现, 由调用方降级处理 */
        return WJZKERNEL_ERR_NOSYS;

    default:
        return WJZKERNEL_ERR_INVAL;
    }
    return WJZKERNEL_OK;
}
