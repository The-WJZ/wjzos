/*
 * click.c — 终端可点击区域映射
 *
 * 终端输出里有两类可点内容:
 *   - help 命令名: 点击后把命令填入当前输入行 (用户回车执行);
 *   - ls 目录项: 仅目录可点, 点击后自动 cd 进去并刷新列表; 普通文件不动作。
 *
 * 映射绑定到历史行的全局序号 serial (见 console.c 回滚缓冲), 而不是屏幕行号:
 * 滚轮上滚/下滚只改 console 的 view_off, 命中时由 console 把屏幕行换算回 serial,
 * 历史里的条目因此仍然可点。环形缓冲挤出旧行时, console 调 drop_before() 清掉
 * 过期登记。
 *
 * 坐标换算全部走 console.c 的 WJZKernel_console_cell_at() / serial_at_row(),
 * 这里不直接关心像素/行高。
 */

#include "WJZKernel.h"
#include <string.h>

enum { CLK_CMD = 1, CLK_DIR = 2, CLK_FILE = 3 };

#define CLK_MAX  128
#define CLK_ARG  96

typedef struct {
    int  serial;                    /* 所属历史行序号 (console sb_next 体系) */
    int  col0;                      /* 起始列 (字符格) */
    int  kind;
    char arg[CLK_ARG];              /* 命令名 / 目录或文件名 (原始 UTF-8 字节) */
} clk_reg_t;

static clk_reg_t g_regs[CLK_MAX];
static int  g_n;
static int  g_prev_down;            /* 上一次鼠标左键状态, 用于识别按下 */

/* 一个字符串在终端里占的列宽: ASCII 1 格, CJK 码点 2 格 (与 console.c 一致) */
static int utf8_width(const char *s) {
    int w = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        if (*p < 0x80) { w += 1; p += 1; continue; }
        if ((p[0] & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) { w += 2; p += 2; continue; }
        if ((p[0] & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
            w += 2; p += 3; continue;
        }
        w += 1; p += 1;
    }
    return w;
}

static void add(int serial, int col0, int kind, const char *arg) {
    if (!arg || !*arg) return;
    if (g_n >= CLK_MAX) {
        /* 表满时挤掉最早登记的一条, 避免长会话/多次 ls 后新行不可点 */
        for (int i = 1; i < g_n; i++) g_regs[i - 1] = g_regs[i];
        g_n = CLK_MAX - 1;
    }
    clk_reg_t *r = &g_regs[g_n];
    r->serial = serial;
    r->col0 = col0;
    r->kind = kind;
    strncpy(r->arg, arg, CLK_ARG - 1);
    r->arg[CLK_ARG - 1] = '\0';
    g_n++;
}

void WJZKernel_click_clear(void) {
    g_n = 0;
    g_prev_down = 0;
}

/* 环形缓冲挤出旧行: 序号 < min_serial 的登记全部丢弃 */
void WJZKernel_click_drop_before(int min_serial) {
    if (min_serial <= 0) { WJZKernel_click_clear(); return; }
    int w = 0;
    for (int i = 0; i < g_n; i++) {
        if (g_regs[i].serial >= min_serial) g_regs[w++] = g_regs[i];
    }
    g_n = w;
}

void WJZKernel_click_record_cmd(const char *name) {
    int cx, cy;
    WJZKernel_console_get_cursor(&cx, &cy);
    add(WJZKernel_console_current_serial(), cx, CLK_CMD, name);
}

void WJZKernel_click_record_entry(const char *name, int is_dir) {
    int cx, cy;
    WJZKernel_console_get_cursor(&cx, &cy);
    add(WJZKernel_console_current_serial(), cx, is_dir ? CLK_DIR : CLK_FILE, name);
}

static int find(int serial, int col) {
    for (int i = 0; i < g_n; i++) {
        clk_reg_t *r = &g_regs[i];
        if (r->serial != serial) continue;
        int w = utf8_width(r->arg);
        if (col >= r->col0 && col < r->col0 + w) return i;
    }
    return -1;
}

/* 鼠标事件入口 (console 等输入时转发)。只在左键按下沿触发, 拖动/移动不误触。 */
void WJZKernel_click_mouse(int x, int y, uint32_t buttons) {
    int down = (buttons & 1) ? 1 : 0;
    if (down && !g_prev_down) {
        int row, col, ok;
        WJZKernel_console_cell_at(x, y, &row, &col, &ok);
        if (ok) {
            int serial, sok;
            WJZKernel_console_serial_at_row(row, &serial, &sok);
            if (sok) {
                int i = find(serial, col);
                if (i >= 0) {
                    if (g_regs[i].kind == CLK_CMD)
                        WJZKernel_shell_fill_input(g_regs[i].arg);
                    else if (g_regs[i].kind == CLK_DIR)
                        WJZKernel_shell_click_dir(g_regs[i].arg);
                    /* CLK_FILE: 普通文件不可进入, 忽略点击 */
                }
            }
        }
    }
    g_prev_down = down;
}
