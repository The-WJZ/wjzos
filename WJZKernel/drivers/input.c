/*
 * drivers/input.c — WJZOS 自研输入驱动
 * 替代 libinput，处理键盘/触摸/鼠标
 */

#include "WJZKernel.h"
#include "fb.h"
#include <stdint.h>
#include <string.h>

/* USB 输入调试输出: settings.conf 里 boot_log=0 时静音 */
#define usb_logf(...) \
    do { if (WJZKernel_settings_boot("boot_log", 0)) WJZKernel_console_printf(__VA_ARGS__); } while (0)

/* 逐报告级别的抓包日志: 默认完全关闭 (settings.conf 里 usb_dbg=1 才开)。
 * 每按一个键就往终端插一行, 会把命令行回显和 TUI 画面搅乱, 所以不给 boot_log 管。 */
#define usb_dbgf(...) \
    do { if (WJZKernel_settings_live("usb_dbg", 0)) WJZKernel_console_printf(__VA_ARGS__); } while (0)

/* ═══════════════════════════════════════════════════════════════
 *  PS/2 键盘驱动
 * ═══════════════════════════════════════════════════════════════ */

#define KBD_DATA_PORT   0x60
#define KBD_STATUS_PORT 0x64
#define KBD_CMD_PORT    0x64

/* 扫描码 → ASCII 映射 (简化) */
static const char scancode_to_ascii[128] = {
    0,  27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']', '\n',
    0,  'a','s','d','f','g','h','j','k','l',';','\'','`',
    0,  '\\','z','x','c','v','b','n','m',',','.','/',  0,
    '*', 0, ' ', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};

static int g_shift = 0;
static int g_ctrl = 0;
static int g_alt = 0;

/* 输入事件队列 */
#define INPUT_QUEUE_SIZE 128
static WJZKernel_input_event_t g_input_queue[INPUT_QUEUE_SIZE];
static int g_input_head = 0, g_input_tail = 0, g_input_count = 0;

static uint64_t irq_save(void) {
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static void irq_restore(uint64_t flags) {
    if (flags & (1ULL << 9)) __asm__ volatile("sti" : : : "memory");
}

/* PS/2 中断处理与 USB/浏览器轮询都会调用 push_event, 关中断保护队列计数与尾指针 */
static void push_event(const WJZKernel_input_event_t *ev) {
    uint64_t flags = irq_save();
    if (g_input_count < INPUT_QUEUE_SIZE) {
        g_input_queue[g_input_tail] = *ev;
        g_input_tail = (g_input_tail + 1) % INPUT_QUEUE_SIZE;
        g_input_count++;
    }
    irq_restore(flags);
}

static int pop_event(WJZKernel_input_event_t *ev) {
    uint64_t flags = irq_save();
    if (g_input_count <= 0) { irq_restore(flags); return 0; }
    *ev = g_input_queue[g_input_head];
    g_input_head = (g_input_head + 1) % INPUT_QUEUE_SIZE;
    g_input_count--;
    irq_restore(flags);
    return 1;
}

/* PS/2 键盘中断处理 */
void kbd_isr(void) {
    uint8_t scancode = inb(KBD_DATA_PORT);

    bool pressed = !(scancode & 0x80);
    scancode &= 0x7F;

    /* 特殊键 */
    if (scancode == 0x2A || scancode == 0x36) { g_shift = pressed; return; }
    if (scancode == 0x1D) { g_ctrl = pressed; return; }
    if (scancode == 0x38) { g_alt = pressed; return; }

    if (!pressed) return;

    char c;
    switch (scancode) {
    case 0x48: c = (char)WJZKERNEL_KEY_UP;    break;
    case 0x50: c = (char)WJZKERNEL_KEY_DOWN;  break;
    case 0x4B: c = (char)WJZKERNEL_KEY_LEFT;  break;
    case 0x4D: c = (char)WJZKERNEL_KEY_RIGHT; break;
    case 0x49: c = (char)WJZKERNEL_KEY_PGUP;  break;
    case 0x51: c = (char)WJZKERNEL_KEY_PGDN;  break;
    case 0x47: c = (char)WJZKERNEL_KEY_HOME;  break;
    case 0x4F: c = (char)WJZKERNEL_KEY_END;   break;
    default:   c = scancode_to_ascii[scancode]; break;
    }
    if (!c) return;

    if (g_shift && c >= 'a' && c <= 'z') c -= 32;
    /* Shift + 数字/符号键的上档字符 (美式布局) */
    if (g_shift) {
        if (c >= '0' && c <= '9') {
            static const char uppers[] = "!@#$%^&*()";
            c = uppers[c - '0'];
        } else if (c == '-') c = '_';
        else if (c == '=') c = '+';
        else if (c == '[') c = '{';
        else if (c == ']') c = '}';
        else if (c == ';') c = ':';
        else if (c == '\'') c = '\"';
        else if (c == ',') c = '<';
        else if (c == '.') c = '>';
        else if (c == '/') c = '?';
        else if (c == '\\') c = '|';
        else if (c == '`') c = '~';
    }

    /* Ctrl + 字母 -> 控制字符 (Ctrl-C=3, Ctrl-D=4, Ctrl-L=12) */
    if (g_ctrl && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 1);
    if (g_ctrl && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 1);

    /* Ctrl+Space 换输入法: 空格没有对应的控制字符, 用一个专门的哨兵值。
     * 不能用 0x00 —— console_getchar 把它当"修饰键按下"过滤掉。 */
    if (g_ctrl && scancode == 0x39) c = (char)WJZKERNEL_KEY_CTRL_SPACE;

    WJZKernel_input_event_t ev = {
        .type = WJZKERNEL_EVENT_KEY,
        .timestamp_ns = WJZKernel_timer_monotonic_ns(),
        .key = { .keycode = scancode, .pressed = true, .ch = c }
    };
    push_event(&ev);
}

/* ═══════════════════════════════════════════════════════════════
 *  PS/2 鼠标驱动 (8042 辅助端口)
 * ═══════════════════════════════════════════════════════════════ */

#define PS2_ACK      0xFA
#define PS2_TIMEOUT  100000u

/* 等待 8042 输入缓冲区空 (bit1=0); 有界重试, 超时返回 -1 */
static int kbd_wait_input_clear(unsigned timeout) {
    while (timeout--) {
        if ((inb(KBD_STATUS_PORT) & 0x02) == 0) return 0;
    }
    return -1;
}

/* 等待 8042 输出缓冲区满 (bit0=1); 有界重试, 超时返回 -1 */
static int kbd_wait_output_full(unsigned timeout) {
    while (timeout--) {
        if (inb(KBD_STATUS_PORT) & 0x01) return 0;
    }
    return -1;
}

/* 向辅助端口写一个字节并读走 ACK, 避免 ACK 残留在输出缓冲区 */
static int ps2_mouse_write(uint8_t byte) {
    if (kbd_wait_input_clear(PS2_TIMEOUT) < 0) return -1;

    outb(KBD_CMD_PORT, 0xD4);          /* 下一条 0x60 数据发往辅助端口 */
    if (kbd_wait_input_clear(PS2_TIMEOUT) < 0) return -1;

    outb(KBD_DATA_PORT, byte);
    if (kbd_wait_output_full(PS2_TIMEOUT) < 0) return -1;

    return (inb(KBD_DATA_PORT) == PS2_ACK) ? 0 : -1;
}

/* 3/4 字节数据包重组状态。IntelliMouse 协议是 4 字节, 第 4 字节带滚轮和侧键;
 * 不支持滚轮的普通鼠标仍用 3 字节包。 */
static uint8_t g_mouse_packet[4];
static int g_mouse_index = 0;
static int g_mouse_need = 3;
static int g_mouse_wheel = 0;

/* 往队列里塞一个鼠标事件 (PS/2 和 USB 鼠标共用)
 * buttons: bit0=左键 bit1=右键 bit2=中键; wheel: 正=向上滚 */
static void push_mouse_event(int32_t dx, int32_t dy, uint32_t buttons, int32_t wheel) {
    WJZKernel_input_event_t ev = {
        .type = WJZKERNEL_EVENT_MOUSE,
        .timestamp_ns = WJZKernel_timer_monotonic_ns(),
        .mouse = {
            .dx = dx,
            .dy = dy,
            .buttons = buttons & 0x07,
            .wheel = wheel,
        }
    };
    push_event(&ev);
}

/* PS/2 鼠标中断处理 (IRQ12) */
void mouse_isr(void) {
    uint8_t byte = inb(KBD_DATA_PORT);

    /* 包首字节 bit3 必须为 1; 否则丢弃并重新同步 */
    if (g_mouse_index == 0 && !(byte & 0x08)) {
        g_mouse_index = 0;
        return;
    }

    g_mouse_packet[g_mouse_index++] = byte;
    if (g_mouse_index < g_mouse_need) return;
    g_mouse_index = 0;

    uint8_t flags = g_mouse_packet[0];

    /* bit6/bit7 = X/Y 溢出, 丢弃整个样本 (索引已复位) */
    if (flags & 0xC0) return;

    int32_t dx = g_mouse_packet[1];
    int32_t dy = g_mouse_packet[2];
    /* bit4/bit5 为 X/Y 符号位; Y 保持 PS/2 的正向上语义 */
    if (flags & 0x10) dx -= 256;
    if (flags & 0x20) dy -= 256;

    int32_t wheel = 0;
    if (g_mouse_wheel && g_mouse_need == 4) {
        /* IntelliMouse 第 4 字节: 低 4 位是滚轮, 4-bit 有符号补码。
         * PS/2 的 Z 正向是向下滚, 内核统一成"向上为正", 这里取反。 */
        int z = g_mouse_packet[3] & 0x0F;
        if (z & 0x08) z -= 16;
        wheel = -z;
    }

    push_mouse_event(dx, dy, (uint32_t)(flags & 0x07), wheel);
}

/* 轮询鼠标事件: 从共享输入队列中摘除最早的一个鼠标事件。
 * 返回 1 表示取到事件, 0 表示队列中没有鼠标事件。 */
int WJZKernel_mouse_poll(int *dx, int *dy, uint8_t *buttons) {
    uint64_t flags;
    int found = 0;

    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) : : "memory");

    for (int i = 0; i < g_input_count; i++) {
        int idx = (g_input_head + i) % INPUT_QUEUE_SIZE;
        if (g_input_queue[idx].type != WJZKERNEL_EVENT_MOUSE) continue;

        if (dx) *dx = g_input_queue[idx].mouse.dx;
        if (dy) *dy = g_input_queue[idx].mouse.dy;
        if (buttons) *buttons = (uint8_t)g_input_queue[idx].mouse.buttons;

        /* 删除队列中间的这个事件, 其余事件顺序不变 */
        for (int j = i; j < g_input_count - 1; j++) {
            int cur = (g_input_head + j) % INPUT_QUEUE_SIZE;
            int nxt = (g_input_head + j + 1) % INPUT_QUEUE_SIZE;
            g_input_queue[cur] = g_input_queue[nxt];
        }
        g_input_count--;
        g_input_tail = (g_input_tail + INPUT_QUEUE_SIZE - 1) % INPUT_QUEUE_SIZE;
        found = 1;
        break;
    }

    if (flags & (1ULL << 9)) __asm__ volatile("sti");
    return found;
}

/* ═══════════════════════════════════════════════════════════════
 *  I2C 触摸屏驱动 (简化版)
 * ═══════════════════════════════════════════════════════════════ */

/* 触摸屏 I2C 地址 (通常 0x38 或 0x5D) */
#define TOUCH_I2C_ADDR 0x38

/* 触摸数据结构 */
typedef struct {
    uint8_t  num_points;
    int16_t  x[10];
    int16_t  y[10];
    uint16_t pressure[10];
} touch_data_t;

static void parse_touch_data(const uint8_t *data, touch_data_t *touch) {
    /* FT5x06 系列触摸屏数据格式 */
    touch->num_points = data[2] & 0x0F;
    if (touch->num_points > 10) touch->num_points = 10;

    for (int i = 0; i < touch->num_points; i++) {
        int base = 3 + i * 6;
        touch->x[i] = ((data[base] & 0x0F) << 8) | data[base + 1];
        touch->y[i] = ((data[base + 2] & 0x0F) << 8) | data[base + 3];
        touch->pressure[i] = data[base + 4];
    }
}

/* 触摸屏中断处理 */
void touch_isr(void) {
    uint8_t data[64];
    /* 从 I2C 读取触摸数据 */
    i2c_read(TOUCH_I2C_ADDR, data, sizeof(data));

    touch_data_t touch;
    parse_touch_data(data, &touch);

    for (int i = 0; i < touch.num_points; i++) {
        WJZKernel_input_event_t ev = {
            .type = WJZKERNEL_EVENT_TOUCH,
            .timestamp_ns = WJZKernel_timer_monotonic_ns(),
            .touch = {
                .x = touch.x[i],
                .y = touch.y[i],
                .slot = i,
                .down = (touch.pressure[i] > 0),
            }
        };
        push_event(&ev);
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  USB HID 驱动 (简化)
 * ═══════════════════════════════════════════════════════════════ */

/* 老接口保留: 现在 USB 是由轮询驱动的 (没有中断路由), 见上面的 poll */
void usb_hid_isr(void) {
    WJZKernel_input_usb_poll();
}

/* ═══════════════════════════════════════════════════════════════
 *  USB HID 键盘 (boot protocol, 见 drivers/usb.c)
 *
 *  报告格式: [修饰键, 保留, 键1..键6]。修饰键 bit0/1 = 左/右 Ctrl,
 *  bit1/5 = 左/右 Shift。按下 = 这轮出现在键表里、上一轮不在。
 * ═══════════════════════════════════════════════════════════════ */

static uint8_t g_hid_prev[6];

/* HID 用法号 → 字符 (美式布局)。0x80 以上的是方向键/翻页键 */
static char hid_char(uint8_t usage, int shift) {
    if (usage >= 0x04 && usage <= 0x1D) {
        char c = (char)('a' + (usage - 0x04));
        return shift ? (char)(c - 32) : c;
    }
    /* HID usage 0x1E..0x27 = 数字 1..9 和 0。上界必须写到 0x27,
     * 少写一个就会让 "0" 键落到 switch 的 default 被丢掉。 */
    if (usage >= 0x1E && usage <= 0x27) {
        static const char num[] = "1234567890";
        static const char sym[] = "!@#$%^&*()";
        int i = usage - 0x1E;
        return shift ? sym[i] : num[i];
    }

    switch (usage) {
    case 0x28: return '\n';
    case 0x29: return 27;
    case 0x2A: return '\b';
    case 0x2B: return '\t';
    case 0x2C: return ' ';
    case 0x2D: return shift ? '_' : '-';
    case 0x2E: return shift ? '+' : '=';
    case 0x2F: return shift ? '{' : '[';
    case 0x30: return shift ? '}' : ']';
    case 0x31: return shift ? '|' : '\\';
    case 0x33: return shift ? ':' : ';';
    case 0x34: return shift ? '"' : '\'';
    case 0x35: return shift ? '~' : '`';
    case 0x36: return shift ? '<' : ',';
    case 0x37: return shift ? '>' : '.';
    case 0x38: return shift ? '?' : '/';
    case 0x4F: return (char)WJZKERNEL_KEY_RIGHT;
    case 0x50: return (char)WJZKERNEL_KEY_LEFT;
    case 0x51: return (char)WJZKERNEL_KEY_DOWN;
    case 0x52: return (char)WJZKERNEL_KEY_UP;
    case 0x4B: return (char)WJZKERNEL_KEY_PGUP;
    case 0x4E: return (char)WJZKERNEL_KEY_PGDN;
    case 0x4A: return (char)WJZKERNEL_KEY_HOME;
    case 0x4D: return (char)WJZKERNEL_KEY_END;
    default:   return 0;
    }
}

static int hid_in_prev(uint8_t usage) {
    for (int i = 0; i < 6; i++)
        if (g_hid_prev[i] == usage) return 1;
    return 0;
}

static void usb_kbd_report(const uint8_t *r, int len) {
    if (len < 3) return;

    /* 这里原本每次开机打印前 6 条按键报告, 会把终端回显搅乱(打一半命令插一行日志)。
     * 需要抓包时把下面两行取消注释即可。 */
    /* if (r[2] || r[3]) usb_logf("[usb] 键盘报告 %d 字节, 修饰=%x, 键=%x %x\n", len, r[0], r[2], r[3]); */

    uint8_t mods = r[0];
    int shift = (mods & 0x22) != 0;      /* 左右 Shift */
    int ctrl  = (mods & 0x11) != 0;      /* 左右 Ctrl */

    for (int i = 2; i < len && i < 8; i++) {
        uint8_t usage = r[i];
        if (usage == 0) continue;
        if (hid_in_prev(usage)) continue;      /* 这一轮还按着, 不算新按下 */

        char c = hid_char(usage, shift);

        /* Ctrl+字母 → 控制字符 (Ctrl-C = 3 等) */
        if (ctrl && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 1);
        if (ctrl && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 1);
        if (ctrl && usage == 0x2C) c = (char)WJZKERNEL_KEY_CTRL_SPACE;

        if (!c) continue;

        WJZKernel_input_event_t ev = {
            .type = WJZKERNEL_EVENT_KEY,
            .timestamp_ns = WJZKernel_timer_monotonic_ns(),
            .key = { .keycode = usage, .pressed = true, .ch = c }
        };
        push_event(&ev);
    }

    for (int i = 0; i < 6; i++) g_hid_prev[i] = (i + 2 < len) ? r[i + 2] : 0;
}

/* HID boot protocol 鼠标报告: [按键, dx, dy] (可能还有滚轮) */
static void usb_mouse_report(const uint8_t *r, int len) {
    if (len < 3) return;

    /* 同键盘: 逐报告日志会把终端弄乱, 默认关掉。 */
    /* usb_logf("[usb] 鼠标报告 %d 字节, 键=%x, dx=%d dy=%d\n",
                len, r[0], (int)(int8_t)r[1], (int)(int8_t)r[2]); */

    /* HID 鼠标的 dy 是"向下为正", 内核内部统一用 PS/2 那套"向上为正",
     * 不取反的话指针上下会反着走。 */
    push_mouse_event((int32_t)(int8_t)r[1], -(int32_t)(int8_t)r[2],
                     (uint32_t)(r[0] & 0x07),
                     len >= 4 ? (int32_t)(int8_t)r[3] : 0);
}

/* ── 绝对坐标设备 (UTM/QEMU usb-tablet、触控屏) ──────────────────
 *
 * 报告布局不是固定的, 由 HID 报告描述符决定 (drivers/usb.c 里解出了
 * 每个字段的位偏移)。这里按位取值, 再把设备逻辑范围线性映射到帧缓冲
 * 像素, 发一条 abs=1 的鼠标事件 —— 终端/浏览器收到后用 set 而不是 move,
 * 指针就"跟手"而不是累积漂移。
 */
static uint32_t hid_bits(const uint8_t *r, int len, int off, int n) {
    uint32_t v = 0;
    if (off < 0 || n <= 0 || n > 32) return 0;
    if ((off + n + 7) / 8 > len) return 0;
    for (int i = 0; i < n; i++) {
        int b = off + i;
        if (r[b >> 3] & (1u << (b & 7))) v |= 1u << i;
    }
    return v;
}

static int32_t hid_map(int32_t v, int lmin, int lmax, int out_max) {
    int64_t span = (int64_t)lmax - (int64_t)lmin;
    if (span <= 0 || out_max <= 0) return 0;
    int64_t rel = (int64_t)v - (int64_t)lmin;
    if (rel < 0) rel = 0;
    if (rel > span) rel = span;
    return (int32_t)(rel * out_max / span);
}

static void usb_abs_report(int idx, const uint8_t *r, int len) {
    WJZKernel_hid_abs_t a;
    if (!WJZKernel_usb_hid_abs(idx, &a)) return;

    static int said;
    if (!said) {
        said = 1;
        usb_dbgf("[usb] 触控映射: 逻辑 %d..%d / %d..%d, 布局 %d/%d,%d/%d, 翻转 x=%d y=%d, 绝对=%d\n",
                                 a.x_lmin, a.x_lmax, a.y_lmin, a.y_lmax,
                                 a.x_off, a.x_size, a.y_off, a.y_size,
                                 WJZKernel_settings_live("touch_flip_x", 0),
                                 WJZKernel_settings_live("touch_flip_y", 0),
                                 WJZKernel_settings_live("touch_abs", 1));
    }

    uint32_t btn = hid_bits(r, len, a.btn_off, a.btn_n);
    int32_t  x   = (int32_t)hid_bits(r, len, a.x_off, a.x_size);
    int32_t  y   = (int32_t)hid_bits(r, len, a.y_off, a.y_size);

    /* 滚轮字段 (usage 0x38, 有符号, 相对量): 只取符号与大小, 单次最多 ±3 行 */
    int32_t wh = 0;
    if (a.wheel_size > 0 && a.wheel_size <= 32 && a.wheel_off >= 0) {
        uint32_t raw = hid_bits(r, len, a.wheel_off, a.wheel_size);
        if (a.wheel_size < 32 && (raw & (1u << (a.wheel_size - 1))))
            wh = (int32_t)(raw | (~0u << a.wheel_size));
        else
            wh = (int32_t)raw;
        if (wh > 3) wh = 3;
        if (wh < -3) wh = -3;
    }

    WJZKernel_FB *fb = WJZKernel_fb_get();
    int w = (fb && fb->valid) ? (int)fb->width  - 1 : 1023;
    int h = (fb && fb->valid) ? (int)fb->height - 1 : 767;

    int32_t ax = hid_map(x, a.x_lmin, a.x_lmax, w);
    int32_t ay = hid_map(y, a.y_lmin, a.y_lmax, h);

    /* 方向修正: settings.conf 里 touch_flip_x / touch_flip_y。
     * USB HID 绝对指针/数位板 (含 QEMU usb-tablet) 按规范是左上原点,
     * 所以默认不翻转; UTM 等设备如果 Y 轴反了, 在设置里打开"触控上下翻转"
     * (touch_flip_y=1) 即可。默认翻转会把 QEMU 顶部菜单栏点成屏幕底部。 */
    int flip_y = WJZKernel_settings_live("touch_flip_y", 0);
    if (WJZKernel_settings_live("touch_flip_x", 0)) ax = w - ax;
    if (flip_y)                                     ay = h - ay;

    static int dbg = 0;
    if (dbg < 8) {
        dbg++;
        usb_dbgf("[usb] 绝对指针报告 %d 字节: 键=%x raw=(%d,%d) -> 屏幕 (%d,%d)\n",
                                 len, (unsigned)btn, (int)x, (int)y, (int)ax, (int)ay);
    }

    /* settings.conf: touch_abs=0 时, 绝对坐标设备按普通鼠标解释 ——
     * 用两次报告的差值发相对事件, 指针就不会"跳"到手指按下的位置。 */
    if (!WJZKernel_settings_live("touch_abs", 1)) {
        static int32_t s_lx = -1, s_ly = -1;
        static uint32_t s_lb = 0;
        int32_t dx = (s_lx < 0) ? 0 : ax - s_lx;
        int32_t dy = (s_ly < 0) ? 0 : ay - s_ly;
        int moved = (dx || dy || (btn & 0x07) != s_lb || wh);
        s_lx = ax; s_ly = ay; s_lb = btn & 0x07;
        if (moved) push_mouse_event(dx, -dy, btn & 0x07, wh);   /* 见上: 换成"向上为正" */
        return;
    }

    WJZKernel_input_event_t ev = {
        .type = WJZKERNEL_EVENT_MOUSE,
        .timestamp_ns = WJZKernel_timer_monotonic_ns(),
        .mouse = {
            .dx = 0, .dy = 0,
            .buttons = btn & 0x07,
            .wheel = wh,
            .abs_x = ax, .abs_y = ay,
            .abs = 1,
        }
    };
    push_event(&ev);
}

/* 空闲时被调用: 拉一次 USB 键盘/鼠标的中断端点 */
void WJZKernel_input_usb_poll(void) {
    for (int i = 0; i < 4; i++) {
        int kind = WJZKernel_usb_hid_kind(i);
        if (kind < 1 || kind > 3) continue;
        uint8_t rep[16];
        int len = WJZKernel_usb_hid_poll(i, rep, (int)sizeof(rep));
        if (len < 3) continue;
        if (kind == 1)      usb_kbd_report(rep, len);
        else if (kind == 2) usb_mouse_report(rep, len);
        else                usb_abs_report(i, rep, len);
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  公共接口
 * ═══════════════════════════════════════════════════════════════ */

int WJZKernel_input_init(void) {
    g_input_head = 0;
    g_input_tail = 0;
    g_input_count = 0;

    /* 初始化 PS/2 键盘。
     * 这里绝不能往 0x64(8042 命令口) 写 0xFF: 那不是重置键盘
     * (重置键盘应写 0x60), 在真机上会让 8042 复位 CPU / 卡死。
     * QEMU 会忽略它, 所以只在真机上暴露。键盘上电后即可用,
     * 不需要主动复位。 */

    /* 初始化 PS/2 鼠标 (8042 辅助端口) */
    g_mouse_index = 0;
    g_mouse_need = 3;
    g_mouse_wheel = 0;

    /* 使能辅助端口 (鼠标时钟) */
    if (kbd_wait_input_clear(PS2_TIMEOUT) == 0) {
        outb(KBD_CMD_PORT, 0xA8);
    }

    /* 通过 0xD4 把后续 0x60 数据导向鼠标 */
    (void)ps2_mouse_write(0xF6);   /* 恢复默认参数 */
    /* IntelliMouse 探测: 200/100/80 采样率握手后读设备 ID, 3/4 表示支持滚轮,
     * 之后数据包变 4 字节; 普通鼠标会继续返回 ID 0, 仍按 3 字节解析。 */
    (void)ps2_mouse_write(0xF3); (void)ps2_mouse_write(200);
    (void)ps2_mouse_write(0xF3); (void)ps2_mouse_write(100);
    (void)ps2_mouse_write(0xF3); (void)ps2_mouse_write(80);
    if (ps2_mouse_write(0xF2) == 0 && kbd_wait_output_full(PS2_TIMEOUT) == 0) {
        int mid = inb(KBD_DATA_PORT);
        if (mid == 3 || mid == 4) {
            g_mouse_wheel = 1;
            g_mouse_need = 4;
        }
    }
    (void)ps2_mouse_write(0xF3);   /* 设置采样率 */
    (void)ps2_mouse_write(0x64);   /* 100 Hz */
    (void)ps2_mouse_write(0xE8);   /* 设置分辨率 */
    (void)ps2_mouse_write(0x03);   /* 8 counts/mm */
    (void)ps2_mouse_write(0xF4);   /* 开启数据上报 */

    /* 0xA8 只是"打开辅助接口", 而 8042 命令字节里的 bit1 (辅助端口中断)
     * 默认是 0。不把它置 1, 鼠标数据只会堆在 8042 输出缓冲区里, IRQ12
     * 永远不到 CPU; 缓冲区满之后连键盘字节都进不来 —— 现象就是"鼠标
     * 一动, 键盘立刻失灵"。
     * 这里必须放在最后: 前面的鼠标命令要靠输出缓冲区读 ACK, 提前开中断
     * 会让 mouse_isr 抢走 ACK 字节。 */
    uint8_t cfg = 0;
    int have_cfg = 0;
    if (kbd_wait_input_clear(PS2_TIMEOUT) == 0) outb(KBD_CMD_PORT, 0x20);
    if (kbd_wait_output_full(PS2_TIMEOUT) == 0) {
        cfg = inb(KBD_DATA_PORT);
        cfg |= 0x02;                 /* bit1: 允许辅助端口中断 (IRQ12) */
        cfg &= (uint8_t)~0x20;       /* bit5: 0 = 辅助端口时钟开启 */
        have_cfg = 1;
    }

    /* 注册中断处理 (原型在 WJZKernel.h) */
    irq_register(1, kbd_isr);      /* IRQ1 = 键盘 */
    irq_register(12, mouse_isr);   /* IRQ12 = PS/2 鼠标 (辅助端口) */

    if (have_cfg) {
        /* 丢掉缓冲区里可能残留的字节, 否则第一个真实包会错位 */
        for (int i = 0; i < 16 && (inb(KBD_STATUS_PORT) & 0x01); i++)
            (void)inb(KBD_DATA_PORT);

        if (kbd_wait_input_clear(PS2_TIMEOUT) == 0) outb(KBD_CMD_PORT, 0x60);
        if (kbd_wait_input_clear(PS2_TIMEOUT) == 0) outb(KBD_DATA_PORT, cfg);
    }

    /* 鼠标在从片, idt.c 的 pic_init 屏蔽了主片 IRQ2 级联线,
     * 这里必须解除, 否则 IRQ12 永远送不到 CPU。 */
    outb(0x21, inb(0x21) & ~0x04);

    return 0;
}

/* 浏览器串口输入注入 (qemu-wasm 的 COM2 协议) */
void WJZKernel_browser_push_key(unsigned char ch) {
    if (!ch) return;
    WJZKernel_input_event_t ev = {
        .type = WJZKERNEL_EVENT_KEY,
        .timestamp_ns = WJZKernel_timer_monotonic_ns(),
        .key = { .keycode = 0, .pressed = true, .ch = (char)ch }
    };
    push_event(&ev);
}

void WJZKernel_browser_push_mouse_abs(int x, int y, uint32_t buttons, int32_t wheel) {
    WJZKernel_input_event_t ev = {
        .type = WJZKERNEL_EVENT_MOUSE,
        .timestamp_ns = WJZKernel_timer_monotonic_ns(),
        .mouse = {
            .dx = 0, .dy = 0,
            .buttons = buttons & 0x07,
            .wheel = wheel,
            .abs_x = x, .abs_y = y,
            .abs = 1,
        }
    };
    push_event(&ev);
}

extern void WJZKernel_browser_tick(void);

int WJZKernel_input_read(WJZKernel_input_event_t *event) {
    WJZKernel_frame_tick();     /* 开发者模式: 每帧截图 (开关关闭时立即返回) */
    /* 阻塞等待事件。
     *
     * 这里只能用 `sti; hlt`, 绝不能在后面加 `cli`: 一旦 cli 之后带着
     * IF=0 返回, 调用方下一轮若队列非空就会直接读到事件并再次返回,
     * 中断一直关着, 键盘再也不会产生新事件 —— 终端当场死锁。
     * `sti; hlt` 的语义是"开中断并停机, 等下一条中断把我们叫醒"。 */
    while (g_input_count == 0) {
        /* 没有 PS/2 事件时顺便问一下 USB 键盘 (UTM/QEMU 把输入接在 USB 上) */
        WJZKernel_input_usb_poll();
        WJZKernel_browser_tick();   /* qemu-wasm 串口输入 + 脏块帧输出 */
        if (g_input_count > 0) break;
        __asm__ volatile("sti; hlt");
    }

    while (!pop_event(event))
        ;
    return 0;
}

int WJZKernel_input_poll(WJZKernel_input_event_t *events, int max_events) {
    WJZKernel_frame_tick();
    int n = 0;
    while (n < max_events && pop_event(&events[n]))
        n++;
    return n;
}
