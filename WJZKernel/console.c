/*
 * console.c — WJZOS 内核文本控制台
 *
 * 两种后端:
 *   - 图形模式: GRUB 通过 multiboot2 framebuffer tag 给出的线性帧缓冲,
 *     用 8x16 ASCII 字模 / 16x16 GB2312 字模逐字贴图 (支持中文)。
 *   - 文本模式: 传统 VGA 文本模式 (0xB8000, 80x25, 每字符 2 字节),
 *     作为没有帧缓冲时的后备。中文退化为 CP437 制表符或 '?'。
 *
 * 输出同时写屏幕和串口: 屏幕给用户看, 串口给调试用 (模拟器 -serial)。
 */

#include "WJZKernel.h"
#include "fb.h"
#include "font.h"
#include "cursor.h"
#include <stdint.h>
#include <stdarg.h>
#include <string.h>

/* main.c 中的串口输出 (非 static, 供这里镜像一份日志) */
extern void serial_putc(char c);
/* qemu-wasm 浏览器模式: 串口键鼠注入 + 脏块帧输出; 终端等待输入时也必须驱动它 */
extern void WJZKernel_browser_tick(void);

/* ═══════════════════════════════════════════════════════════════
 *  模式与几何
 * ═══════════════════════════════════════════════════════════════ */

#define CELL_W  8
#define CELL_H  16              /* 字模高度 */
#define ROW_H   18              /* 行距: 16 + 2, 否则汉字上下行会贴在一起 */
#define ROW_OFF 1               /* 字形在行内的垂直偏移 */

static int g_gfx;               /* 1 = 图形帧缓冲, 0 = VGA 文本 */
static int g_y0 = 0;            /* 顶部留白 (标签栏高度); 文本从这行以下开始 */
static int g_cx = 0;
static int g_cy = 0;
static int g_cols = 80;
static int g_rows = 25;
static int g_fg = COL_LIGHTGRAY;
static int g_bg = COL_BLACK;

/* ── 回滚缓冲 (scrollback) ────────────────────────────────────────
 * 历史行环形缓冲 + 全局行序号 serial。屏幕行 r 对应的历史序号为:
 *   serial = (sb_next - 1) - view_off - (g_rows - 1 - r)
 * 滚轮只改 view_off; 新输出/键入时 view_off 归零, 回到跟随最新。
 * 点击登记也按 serial 绑定 (见 click.c), 历史行被环形缓冲挤出时随
 * drop_before 一并清掉。 */
#define SB_MAX   384
#define SB_COLS  160

static uint16_t sb_cp[SB_MAX][SB_COLS];
static uint8_t  sb_col[SB_MAX][SB_COLS];
static int      sb_len[SB_MAX];
static int      sb_count;          /* 缓冲内有效行数 0..SB_MAX */
static int      sb_next;            /* 下一行序号; 当前活动行 = sb_next-1 */
static int      view_off;          /* 向上回看的行数, 0 = 跟随最新 */

/* VGA 16 色 -> 0x00RRGGBB */
static const uint32_t g_pal[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
    0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
    0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

static uint32_t pal_of(int idx) {
    return g_pal[idx & 0x0F];
}

/* ═══════════════════════════════════════════════════════════════
 *  文本光标 (插入符)
 *
 *  图形模式下没有硬件光标, 自己在当前字符格底部画一条短横杠;
 *  等键盘输入时每 500ms 闪一次。写字符前必须擦掉: 每个格子都要
 *  整块重画 (blit 带背景), 留着会糊在字上。
 *
 *  VGA 文本模式不用管, 硬件光标 (0x3D4/0x3D5) 本来就会闪。
 * ═══════════════════════════════════════════════════════════════ */

#define CARET_H 2

static int s_caret_on      = 1;   /* 允许显示 (图形程序可以临时关掉) */
static int s_caret_painted = 0;   /* 现在真的画在屏幕上 */
static int s_caret_phase   = 1;   /* 闪烁相位: 1 = 亮 */

/* 全屏图形程序 (桌面 / 商店 / 设置) 占着屏幕时, 后台线程的 kprint
 * 会直接盖到壁纸上, 用户看到的就是"桌面上一行行启动日志"。
 * 静音只针对屏幕: 串口照常输出, 调试不受影响。 */
static int s_screen_mute = 0;

void WJZKernel_console_screen_mute(int on) { s_screen_mute = on ? 1 : 0; }

static void caret_strip(uint32_t rgb) {
    WJZKernel_fb_fill((uint32_t)(g_cx * CELL_W),
                      (uint32_t)(g_y0 + g_cy * ROW_H + ROW_H - CARET_H),
                      (uint32_t)CELL_W, CARET_H, rgb);
}

/* 擦掉当前画着的光标 (位置必须还没变) */
static void caret_erase(void) {
    if (!s_caret_painted) return;
    s_caret_painted = 0;
    caret_strip(pal_of(g_bg));
}

/* 在光标位置画出来; 还没在屏上 (攒在行缓冲里) 就不画 */
static void caret_paint(void) {
    if (!g_gfx || !s_caret_on || s_caret_painted) return;
    if (g_cx < 0 || g_cx >= g_cols || g_cy < 0 || g_cy >= g_rows) return;
    caret_strip(pal_of(g_fg));
    s_caret_painted = 1;
}

/* ═══════════════════════════════════════════════════════════════
 *  VGA 文本模式后端
 * ═══════════════════════════════════════════════════════════════ */

#define VGA_MEM       ((volatile uint16_t *)0xB8000)
#define VGA_COLS      80
#define VGA_ROWS      25
#define VGA_CRTC_IDX  0x3D4
#define VGA_CRTC_DAT  0x3D5

static uint16_t blank_cell(void) {
    return (uint16_t)(((g_bg << 4) | (g_fg & 0x0F)) << 8) | ' ';
}

static void move_cursor(void) {
    uint16_t pos = (uint16_t)(g_cy * VGA_COLS + g_cx);
    outb(VGA_CRTC_IDX, 0x0E);                 /* Cursor Location High */
    outb(VGA_CRTC_DAT, (uint8_t)((pos >> 8) & 0xFF));
    outb(VGA_CRTC_IDX, 0x0F);                 /* Cursor Location Low  */
    outb(VGA_CRTC_DAT, (uint8_t)(pos & 0xFF));
}

static void vga_put_glyph(uint8_t ch) {
    VGA_MEM[g_cy * VGA_COLS + g_cx] =
        (uint16_t)(((g_bg << 4) | (g_fg & 0x0F)) << 8) | ch;
}

/* ═══════════════════════════════════════════════════════════════
 *  UTF-8 -> CP437 (仅文本模式回退用)
 * ═══════════════════════════════════════════════════════════════ */

static uint32_t s_utf8_cp;
static int      s_utf8_need;

static uint8_t utf8_map(uint32_t cp) {
    static const struct { uint32_t u; uint8_t c; } t[] = {
        {0x2500,0xC4},{0x2502,0xB3},{0x250C,0xDA},{0x2510,0xBF},
        {0x2514,0xC0},{0x2518,0xD9},{0x251C,0xC3},{0x2524,0xB4},
        {0x252C,0xC2},{0x2534,0xC1},{0x253C,0xC5},
        {0x2550,0xCD},{0x2551,0xBA},{0x2554,0xC9},{0x2557,0xBB},
        {0x255A,0xC8},{0x255D,0xBC},{0x2560,0xCC},{0x2563,0xB9},
        {0x2566,0xCB},{0x2569,0xCA},{0x256C,0xCE},
        {0x2591,0xB0},{0x2592,0xB1},{0x2593,0xB2},
        {0x2588,0xDB},{0x2584,0xDC},{0x258C,0xDD},{0x2580,0xDF},
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        if (t[i].u == cp) return t[i].c;
    return '?';
}

/* ═══════════════════════════════════════════════════════════════
 *  滚动
 * ═══════════════════════════════════════════════════════════════ */

/* 攒够这么多行再一次性滚动 (见 scroll_if_needed) */
#define FLUSH_LINES 20

static void flush_pending(void);        /* 实现放在字符绘制之后 */
static void pend_reset(void);

static void scroll_if_needed(void) {
    if (g_cy < g_rows) return;

    if (g_gfx) {
        /* 图形模式: 先不滚, 把这几行攒着。
         *
         * 每滚一行都要把整个控制台区域 (1024x744x4 ≈ 3MB) 往上搬一遍;
         * 逐行滚就意味着连续 N 行输出要搬 N 次 3MB —— 长输出"每刷一行
         * 卡一下"的根源就是这个。攒够 FLUSH_LINES 行一次滚完, 同样的
         * 位移只需要搬一趟, 单位成本直接除以行数。 */
        if (g_cy - g_rows + 1 >= FLUSH_LINES) flush_pending();
        return;
    }

    /* VGA 文本模式: 搬的是 80x25 个 u16 (几 KB), 逐行滚没有代价 */
    for (int i = 0; i < (VGA_ROWS - 1) * VGA_COLS; i++)
        VGA_MEM[i] = VGA_MEM[i + VGA_COLS];
    uint16_t blank = blank_cell();
    for (int i = 0; i < VGA_COLS; i++)
        VGA_MEM[(VGA_ROWS - 1) * VGA_COLS + i] = blank;
    g_cy = g_rows - 1;
}

/* ═══════════════════════════════════════════════════════════════
 *  字符输出
 * ═══════════════════════════════════════════════════════════════ */

static void gfx_draw_cell(int cx, int cy, const uint8_t *g8) {
    WJZKernel_fb_blit_1bpp((uint32_t)(cx * CELL_W),
                           (uint32_t)(g_y0 + cy * ROW_H + ROW_OFF),
                           g8, 8, 16, pal_of(g_fg), pal_of(g_bg));
}

static void gfx_draw_cjk(int cx, int cy, const uint8_t *g16) {
    WJZKernel_fb_blit_1bpp((uint32_t)(cx * CELL_W),
                           (uint32_t)(g_y0 + cy * ROW_H + ROW_OFF),
                           g16, 16, 16, pal_of(g_fg), pal_of(g_bg));
}

/* ═══════════════════════════════════════════════════════════════
 *  待显示的行 (只在图形模式下用)
 *
 *  光标越过最后一行之后, 新写的行先存进这里, 不立刻画到屏幕;
 *  等攒够 FLUSH_LINES 行 (或者要读键盘之前) 才一次性:
 *    · 把控制台区域往上搬 k 行
 *    · 把缓冲里的 k 行画到最后 k 行
 *  这样"每行一次全屏搬运"就变成"每 k 行一次"。
 * ═══════════════════════════════════════════════════════════════ */

#define PEND_MAX 32
#define COLS_MAX 256

static uint16_t s_pend_cp[PEND_MAX][COLS_MAX];   /* 码点; 0 = 空格, 0xFFFF = 汉字右半格 */
static uint8_t  s_pend_col[PEND_MAX][COLS_MAX];  /* (bg << 4) | fg */
static int      s_pend_len[PEND_MAX];            /* 这一行写到第几格 */

static void pend_reset(void) {
    for (int r = 0; r < PEND_MAX; r++) {
        s_pend_len[r] = 0;
        memset(s_pend_cp[r], 0, sizeof(s_pend_cp[r]));
    }
}

static void pend_put(int row, int col, uint16_t cp) {
    if (row < 0 || row >= PEND_MAX || col < 0 || col >= COLS_MAX) return;
    s_pend_cp[row][col]  = cp;
    s_pend_col[row][col] = (uint8_t)((g_fg & 0x0F) | ((g_bg & 0x0F) << 4));
    if (col + 1 > s_pend_len[row]) s_pend_len[row] = col + 1;
}

static void pend_clear_cell(int row, int col) {
    if (row < 0 || row >= PEND_MAX || col < 0 || col >= COLS_MAX) return;
    s_pend_cp[row][col] = 0;
    /* 擦的是行尾的格子, 就把行长度收回去 */
    if (col + 1 == s_pend_len[row]) s_pend_len[row] = col;
}

/* ── 回滚缓冲: 环形行管理 ─────────────────────────────────────── */

static int sb_active_idx(void) { return (sb_next - 1) % SB_MAX; }

/* 新开一行作为活动行; 容量满时挤出最旧行, 并让 click 清掉过期登记。 */
static void sb_newline(void) {
    if (sb_count < SB_MAX) {
        sb_count++;
    } else {
        /* 最旧有效序号 = sb_next - SB_MAX; 小于它的登记全部失效 */
        WJZKernel_click_drop_before(sb_next - SB_MAX + 1);
    }
    sb_next++;
    int idx = sb_active_idx();
    sb_len[idx] = 0;
    memset(sb_cp[idx], 0, sizeof(sb_cp[idx]));
}

static void sb_put_cell(int col, uint16_t cp) {
    if (sb_count == 0 || col < 0 || col >= SB_COLS) return;
    int idx = sb_active_idx();
    sb_cp[idx][col]  = cp;
    sb_col[idx][col] = (uint8_t)((g_fg & 0x0F) | ((g_bg & 0x0F) << 4));
    if (col + 1 > sb_len[idx]) sb_len[idx] = col + 1;
}

static void sb_clear_cell(int col) {
    if (sb_count == 0 || col < 0 || col >= SB_COLS) return;
    int idx = sb_active_idx();
    sb_cp[idx][col] = 0;
    if (col + 1 == sb_len[idx]) sb_len[idx] = col;
}

/* 把环形缓冲里的一行画到屏幕 y 像素处 (render_view 用) */
static void sb_draw_row(int idx, uint32_t y) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    uint32_t w = fb ? fb->width : (uint32_t)(g_cols * CELL_W);
    if (pal_of(g_bg) != 0)
        WJZKernel_fb_fill(0, y, w, (uint32_t)ROW_H, pal_of(g_bg));

    int len = sb_len[idx];
    for (int cx = 0; cx < len && cx < g_cols; cx++) {
        uint16_t cp = sb_cp[idx][cx];
        if (cp == 0 || cp == 0xFFFF) continue;

        uint8_t col = sb_col[idx][cx];
        uint32_t fg = pal_of(col & 0x0F);
        uint32_t bg = pal_of((col >> 4) & 0x0F);
        uint32_t x  = (uint32_t)(cx * CELL_W);

        if (cp < 0x80) {
            const uint8_t *g = WJZKernel_font_ascii((uint8_t)cp);
            if (!g) g = WJZKernel_font_ascii('?');
            if (g) WJZKernel_fb_blit_1bpp(x, y + ROW_OFF, g, 8, 16, fg, bg);
        } else {
            const uint8_t *g = WJZKernel_font_cjk(cp);
            if (g) WJZKernel_fb_blit_1bpp(x, y + ROW_OFF, g, 16, 16, fg, bg);
        }
    }
}

/* 按当前 view_off 把整屏从环形缓冲重画一遍 (滚轮回看/回到底部时用) */
static void render_view(void) {
    if (!g_gfx) return;
    WJZKernel_FB *fb = WJZKernel_fb_get();
    uint32_t w = fb ? fb->width : (uint32_t)(g_cols * CELL_W);

    int cur = WJZKernel_cursor_is_visible();
    if (cur) WJZKernel_cursor_hide();

    WJZKernel_fb_fill(0, (uint32_t)g_y0, w,
                      (uint32_t)(g_rows * ROW_H), pal_of(g_bg));
    for (int r = 0; r < g_rows; r++) {
        int serial, ok;
        WJZKernel_console_serial_at_row(r, &serial, &ok);
        if (!ok) continue;
        sb_draw_row(serial % SB_MAX, (uint32_t)(g_y0 + r * ROW_H));
    }

    if (cur) WJZKernel_cursor_show();
}

/* 把缓冲/视图状态整体清空 (清屏、切标签用); 不动屏幕像素 */
static void sb_reset(void) {
    sb_count = 0;
    sb_next  = 0;
    view_off = 0;
    sb_newline();
}

/* 把缓冲里的第 prow 行画到屏幕 y 像素处 */
static void pend_draw_row(int prow, uint32_t y) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    uint32_t w = fb ? fb->width : (uint32_t)(g_cols * CELL_W);
    uint32_t bg_rgb = pal_of(g_bg);

    /* 把整行底刷成背景色: 否则短行覆盖不了上一屏残留在这一行的字。
     * 背景是纯黑时可以省掉: 滚动搬空出来的那几行本来就被填成了黑,
     * 而 12~20 行整行重刷是一笔不小的逐像素开销。 */
    if (bg_rgb != 0)
        WJZKernel_fb_fill(0, y, w, (uint32_t)ROW_H, bg_rgb);

    int len = s_pend_len[prow];
    for (int cx = 0; cx < len && cx < g_cols; cx++) {
        uint16_t cp = s_pend_cp[prow][cx];
        if (cp == 0 || cp == 0xFFFF) continue;

        uint8_t col = s_pend_col[prow][cx];
        uint32_t fg = pal_of(col & 0x0F);
        uint32_t bg = pal_of((col >> 4) & 0x0F);
        uint32_t x  = (uint32_t)(cx * CELL_W);

        if (cp < 0x80) {
            const uint8_t *g = WJZKernel_font_ascii((uint8_t)cp);
            if (!g) g = WJZKernel_font_ascii('?');
            if (g) WJZKernel_fb_blit_1bpp(x, y + ROW_OFF, g, 8, 16, fg, bg);
        } else {
            const uint8_t *g = WJZKernel_font_cjk(cp);
            if (g) WJZKernel_fb_blit_1bpp(x, y + ROW_OFF, g, 16, 16, fg, bg);
        }
    }
}

/* 把攒着的行一次画到屏幕上 (光标回到最后一行) */
static void flush_pending(void) {
    if (!g_gfx) return;
    if (g_cy < g_rows) return;

    int k = g_cy - g_rows + 1;
    if (k > PEND_MAX) k = PEND_MAX;         /* 保险: 不该发生 */
    if (k <= 0) return;

    WJZKernel_FB *fb = WJZKernel_fb_get();
    uint32_t w = fb ? fb->width : (uint32_t)(g_cols * CELL_W);
    uint32_t h = fb ? (uint32_t)(fb->height - g_y0) : (uint32_t)(g_rows * ROW_H);

    int cur = WJZKernel_cursor_is_visible();
    if (cur) WJZKernel_cursor_hide();

    if (k >= g_rows) {
        /* 攒的行数比整屏还多: 屏幕上的内容全过期了, 直接重画最后 g_rows 行 */
        WJZKernel_fb_fill(0, (uint32_t)g_y0, w,
                          (uint32_t)(g_rows * ROW_H), pal_of(g_bg));
        int first = k - g_rows;
        for (int i = 0; i < g_rows; i++)
            pend_draw_row(first + i, (uint32_t)(g_y0 + i * ROW_H));
        /* 登记按 serial 绑定, 环形缓冲挤出旧行时才清理, 这里不再清空表 */
    } else {
        /* 一次搬 k 行, 再把新的 k 行贴到底部 */
        WJZKernel_fb_scroll_up_region((uint32_t)g_y0, h, (uint32_t)(k * ROW_H));
        for (int i = 0; i < k; i++)
            pend_draw_row(i, (uint32_t)(g_y0 + (g_rows - k + i) * ROW_H));
    }

    if (cur) WJZKernel_cursor_show();

    pend_reset();
    g_cy = g_rows - 1;
}

void WJZKernel_console_flush(void) {
    flush_pending();
}

/* 写一个 8x16 ASCII 格并前进一格 */
static void put_ascii(uint8_t ch) {
    if (g_gfx) {
        if (g_cy < g_rows) {
            const uint8_t *g = WJZKernel_font_ascii(ch);
            if (!g) g = WJZKernel_font_ascii('?');
            if (g) gfx_draw_cell(g_cx, g_cy, g);
        } else {
            pend_put(g_cy - g_rows, g_cx, (uint16_t)ch);
        }
        sb_put_cell(g_cx, (uint16_t)ch);
    } else {
        vga_put_glyph(ch);
    }
    g_cx++;
    if (g_cx >= g_cols) { g_cx = 0; g_cy++; }
}

/* 输出一个 Unicode 码点 */
static void put_codepoint(uint32_t cp) {
    if (cp < 0x80) { put_ascii((uint8_t)cp); return; }

    /* 全角空格在字模里没有点阵 (空白字模会被生成器跳过), 直接占两格 */
    if (cp == 0x3000 || cp == 0x00A0) { put_ascii(' '); put_ascii(' '); return; }

    if (g_gfx) {
        const uint8_t *g = WJZKernel_font_cjk(cp);
        if (g) {
            /* 16x16 汉字占两格, 不跨行拆分 */
            if (g_cx + 2 > g_cols) { g_cx = 0; g_cy++; }
            if (g_cy < g_rows) {
                gfx_draw_cjk(g_cx, g_cy, g);
            } else {
                int prow = g_cy - g_rows;
                pend_put(prow, g_cx, (uint16_t)cp);
                pend_put(prow, g_cx + 1, 0xFFFF);
            }
            sb_put_cell(g_cx, (uint16_t)cp);
            sb_put_cell(g_cx + 1, 0xFFFF);
            g_cx += 2;
            if (g_cx >= g_cols) { g_cx = 0; g_cy++; }
            return;
        }
        put_ascii('?');
        return;
    }

    put_ascii(utf8_map(cp));
}

static void do_backspace(void) {
    if (g_cx > 0) {
        g_cx--;
    } else if (g_cy > 0) {
        g_cy--;
        g_cx = g_cols - 1;
    }
    if (g_gfx) {
        if (g_cy < g_rows) {
            const uint8_t *sp = WJZKernel_font_ascii(' ');
            if (sp) gfx_draw_cell(g_cx, g_cy, sp);
        } else {
            pend_clear_cell(g_cy - g_rows, g_cx);
        }
        sb_clear_cell(g_cx);
    } else {
        VGA_MEM[g_cy * VGA_COLS + g_cx] = blank_cell();
    }
}

static void do_tab(void) {
    int n = 8 - (g_cx & 7);
    while (n-- > 0) put_ascii(' ');
}

/* ═══════════════════════════════════════════════════════════════
 *  对外接口
 * ═══════════════════════════════════════════════════════════════ */

void WJZKernel_console_init(void) {
    g_cx = 0;
    g_cy = 0;
    g_fg = COL_LIGHTGRAY;
    g_bg = COL_BLACK;

    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (fb && fb->valid && fb->bpp >= 24 && WJZKernel_font_init() == 0) {
        g_gfx  = 1;
        g_cols = (int)(fb->width / CELL_W);
        g_rows = (int)(fb->height / ROW_H);
        if (g_cols < 1) g_cols = 1;
        if (g_rows < 1) g_rows = 1;
    } else {
        g_gfx  = 0;
        g_cols = VGA_COLS;
        g_rows = VGA_ROWS;
    }

    WJZKernel_console_clear();
}

void WJZKernel_console_clear(void) {
    caret_erase();
    WJZKernel_cursor_hide();

    g_cx = 0;
    g_cy = 0;

    pend_reset();
    sb_reset();
    WJZKernel_click_clear();                /* 清屏后旧的可点击条目全部失效 */

    if (g_gfx) {
        WJZKernel_FB *fb = WJZKernel_fb_get();
        uint32_t w = fb ? fb->width : (uint32_t)(g_cols * CELL_W);
        uint32_t h = fb ? fb->height : (uint32_t)(g_rows * CELL_H);
        WJZKernel_fb_fill(0, (uint32_t)g_y0, w, h - (uint32_t)g_y0, pal_of(g_bg));
    } else {
        uint16_t blank = blank_cell();
        for (int i = 0; i < VGA_COLS * VGA_ROWS; i++)
            VGA_MEM[i] = blank;
        move_cursor();
    }

    WJZKernel_cursor_show();
    caret_paint();
}

void WJZKernel_console_set_color(int fg, int bg) {
    caret_erase();
    g_fg = fg & 0x0F;
    g_bg = bg & 0x0F;
    caret_paint();
}

/* 图形程序 (浏览器 / 设置页 / 开机动画) 会自己占满屏幕, 把控制台
 * 光标关掉, 退出时再打开, 免得一条横杠浮在他们的界面上。 */
void WJZKernel_console_caret(int on) {
    if (on) {
        s_caret_on = 1;
        s_caret_phase = 1;
        caret_paint();
    } else {
        caret_erase();
        s_caret_on = 0;
    }
}

int WJZKernel_console_caret_is_on(void) {
    return s_caret_on;
}

static void console_putc_raw(char c) {
    unsigned char u = (unsigned char)c;

    if (c == '\n') serial_putc('\r');
    serial_putc(c);

    if (u >= 0x80) {
        if (s_utf8_need > 0) {
            if ((u & 0xC0) == 0x80) {
                s_utf8_cp = (s_utf8_cp << 6) | (u & 0x3F);
                if (--s_utf8_need == 0) {
                    put_codepoint(s_utf8_cp);
                    scroll_if_needed();
                    if (!g_gfx) move_cursor();
                }
            } else {
                s_utf8_need = 0;
                put_codepoint('?');
                scroll_if_needed();
                if (!g_gfx) move_cursor();
            }
        } else if ((u & 0xE0) == 0xC0) { s_utf8_cp = u & 0x1F; s_utf8_need = 1; }
          else if ((u & 0xF0) == 0xE0) { s_utf8_cp = u & 0x0F; s_utf8_need = 2; }
          else if ((u & 0xF8) == 0xF0) { s_utf8_cp = u & 0x07; s_utf8_need = 3; }
          else {
              put_codepoint('?');
              scroll_if_needed();
              if (!g_gfx) move_cursor();
          }
        return;
    }

    switch (c) {
    case '\n':
        g_cx = 0;
        g_cy++;
        if (g_gfx) sb_newline();
        break;

    case '\r':
        g_cx = 0;
        break;

    case '\b':
        do_backspace();
        break;

    case '\t':
        do_tab();
        break;

    default:
        if (u < 32) break;
        put_ascii(u);
        break;
    }

    scroll_if_needed();
    if (!g_gfx) move_cursor();
}

static char *s_cap_buf = 0;
static int s_cap_cap = 0, s_cap_len = 0, s_cap_active = 0;
void WJZKernel_console_capture_begin(char *buf, int cap) {
    s_cap_buf = buf; s_cap_cap = cap; s_cap_len = 0; s_cap_active = (buf && cap > 0);
    if (buf && cap > 0) buf[0] = 0;
}
int WJZKernel_console_capture_end(void) {
    int n = s_cap_len;
    s_cap_active = 0; s_cap_buf = 0; s_cap_cap = 0;
    return n;
}
int WJZKernel_console_capture_append(char c) {
    if (!s_cap_active || !s_cap_buf) return 0;
    if (s_cap_len < s_cap_cap - 1) { s_cap_buf[s_cap_len++] = c; s_cap_buf[s_cap_len] = 0; }
    return 1;
}

void WJZKernel_console_putc(char c) {
    if (s_cap_active) { WJZKernel_console_capture_append(c); return; }
    /* 静音期: 只走串口, 不碰屏幕, 也不动 g_cx/g_cy —— 退出全屏程序时
     * 屏幕是由快照还原的, 文本坐标必须和快照里那一屏保持一致。 */
    if (s_screen_mute) {
        if (c == '\n') serial_putc('\r');
        serial_putc(c);
        return;
    }

    /* 回看历史时一旦有新输出, 立即回到底部跟随最新 (先把攒行落屏, 再按
     * 跟随视图重画一屏), 之后的字符直接画到底部。 */
    if (view_off > 0) {
        view_off = 0;
        flush_pending();
        render_view();
    }

    /* 指针是直接画在帧缓冲上的: 写字符前先把它下面的背景还原,
     * 写完再放回去, 否则文字会被指针盖住/指针会被文字擦花。
     *
     * 但只在"这一格真的会盖住指针"时才做 —— 指针基本停在屏幕中间,
     * 文字从底部往上刷, 每字符都 hide+show 等于每个字符白画两遍圆,
     * 长输出 (python 一屏一屏地打) 时这是最贵的一笔开销。 */
    if (g_gfx) {
        int hid = 0;
        /* 光标正好在这一格: 先擦掉, 像素才不会跟字模打架
         * (攒在行缓冲里的那几行根本没画, 不用管) */
        caret_erase();
        /* 鼠标指针是直接画在帧缓冲上的: 写字符前先把它下面的背景还原,
         * 写完再放回去, 否则文字会被指针盖住/指针会被文字擦花。
         *
         * 但只在"这一格真的会盖住指针"时才做 —— 指针基本停在屏幕中间,
         * 文字从底部往上刷, 每字符都 hide+show 等于每个字符白画两遍圆,
         * 长输出 (python 一屏一屏地打) 时这是最贵的一笔开销。 */
        if (g_cy < g_rows && WJZKernel_cursor_is_visible() &&
            WJZKernel_cursor_overlaps_rect(g_cx * CELL_W,
                                           g_y0 + g_cy * ROW_H,
                                           CELL_W * 2, ROW_H)) {
            WJZKernel_cursor_hide();
            hid = 1;
        }
        console_putc_raw(c);
        if (hid) WJZKernel_cursor_show();
        caret_paint();
    } else {
        console_putc_raw(c);
    }
}

void WJZKernel_console_puts(const char *s) {
    if (!s) return;
    while (*s) WJZKernel_console_putc(*s++);
}

/* ═══════════════════════════════════════════════════════════════
 *  printf: 支持 %s %c %d %i %u %x %p %%  以及宽度/左对齐/补零
 *
 *  va_arg 的类型必须和格式符实际接收的类型一致。以前无条件用
 *  va_arg(ap, uint64_t) 去读 %u, 而调用方传的是 32 位 unsigned,
 *  变参寄存器的高 32 位是未定义的 —— 会打印出随机值。
 *  现在按 l/ll/z 修饰符区分 32/64 位。
 * ═══════════════════════════════════════════════════════════════ */

static void put_unsigned(uint64_t v, int base, int width, char pad, int left) {
    char tmp[24];
    int  n = 0;
    const char *digits = "0123456789abcdef";

    if (v == 0) tmp[n++] = '0';
    while (v) {
        tmp[n++] = digits[v % (uint64_t)base];
        v /= (uint64_t)base;
    }

    int len = n;                          /* 必须先记住真实长度 */
    if (left) {
        while (n > 0) WJZKernel_console_putc(tmp[--n]);
        for (int i = len; i < width; i++) WJZKernel_console_putc(' ');
    } else {
        while (n < width && n < (int)sizeof(tmp)) tmp[n++] = pad;
        while (n > 0) WJZKernel_console_putc(tmp[--n]);
    }
}

void WJZKernel_console_printf(const char *fmt, ...) {
    if (!fmt) return;
    va_list ap;
    va_start(ap, fmt);

    for (const char *p = fmt; *p; p++) {
        if (*p != '%') {
            WJZKernel_console_putc(*p);
            continue;
        }
        p++;
        if (*p == '\0') break;

        /* 标志: '-' 左对齐, '0' 补零 */
        int  left = 0;
        char pad  = ' ';
        while (*p == '-') { left = 1; p++; }
        if (*p == '0') { pad = '0'; p++; }

        int width = 0;
        while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); p++; }

        /* 长度修饰: l/ll/z 表示 64 位 */
        int is_long = 0;
        while (*p == 'l' || *p == 'z') { is_long = 1; p++; }
        while (*p == 'h') p++;

        switch (*p) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int len = (int)strlen(s);
            if (!left) { for (int i = len; i < width; i++) WJZKernel_console_putc(pad); }
            while (*s) WJZKernel_console_putc(*s++);
            if (left)  { for (int i = len; i < width; i++) WJZKernel_console_putc(' '); }
            break;
        }
        case 'c': {
            char c = (char)va_arg(ap, int);
            if (!left) { for (int i = 1; i < width; i++) WJZKernel_console_putc(pad); }
            WJZKernel_console_putc(c);
            if (left)  { for (int i = 1; i < width; i++) WJZKernel_console_putc(' '); }
            break;
        }
        case 'd':
        case 'i': {
            int64_t v = is_long ? va_arg(ap, int64_t) : (int64_t)va_arg(ap, int);
            if (v < 0) { WJZKernel_console_putc('-'); v = -(v + 1) + 1; }
            put_unsigned((uint64_t)v, 10, width, pad, left);
            break;
        }
        case 'u': {
            uint64_t v = is_long ? va_arg(ap, uint64_t)
                                 : (uint64_t)va_arg(ap, unsigned int);
            put_unsigned(v, 10, width, pad, left);
            break;
        }
        case 'x':
        case 'X': {
            uint64_t v = is_long ? va_arg(ap, uint64_t)
                                 : (uint64_t)va_arg(ap, unsigned int);
            put_unsigned(v, 16, width, pad, left);
            break;
        }
        case 'p': {
            void *pv = va_arg(ap, void *);
            put_unsigned((uint64_t)pv, 16, 16, '0', 0);
            break;
        }
        case '%':
            WJZKernel_console_putc('%');
            break;
        default:
            WJZKernel_console_putc('%');
            WJZKernel_console_putc(*p);
            break;
        }
    }
    va_end(ap);
}

/* ═══════════════════════════════════════════════════════════════
 *  光标位置 (供 shell 行编辑使用)
 * ═══════════════════════════════════════════════════════════════ */

void WJZKernel_console_get_cursor(int *x, int *y) {
    if (x) *x = g_cx;
    if (y) *y = g_cy;
}

void WJZKernel_console_set_cursor(int x, int y) {
    /* 攒着没画的行先落屏, 否则光标坐标会和屏幕内容对不上 */
    flush_pending();
    caret_erase();

    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= g_cols) x = g_cols - 1;
    if (y >= g_rows) y = g_rows - 1;
    g_cx = x;
    g_cy = y;
    if (!g_gfx) move_cursor();
    caret_paint();
}

/*
 * 顶部留白: 标签栏占了屏幕最上面 BAR_H 像素, 控制台的文字、清屏、
 * 滚动都要从这条线以下开始, 否则会把标签栏擦掉。
 * VGA 文本模式没有像素概念, 直接忽略 (返回 0)。
 */
void WJZKernel_console_set_top_inset(int px) {
    if (px < 0) px = 0;
    if (!g_gfx) { g_y0 = 0; return; }

    caret_erase();
    WJZKernel_FB *fb = WJZKernel_fb_get();
    int h = fb ? (int)fb->height : g_rows * ROW_H;
    g_y0 = px;
    g_rows = (h - g_y0) / ROW_H;
    if (g_rows < 1) { g_rows = 1; g_y0 = h - ROW_H; if (g_y0 < 0) g_y0 = 0; }
    caret_paint();
}

int WJZKernel_console_top_inset(void) {
    return g_y0;
}

/* 像素坐标 → 控制台格子。不在文本区 (标签栏上方/越界/文本模式) 时 *ok=0。 */
void WJZKernel_console_cell_at(int x, int y, int *row, int *col, int *ok) {
    *ok = 0;
    if (!g_gfx || !row || !col) return;
    if (y < g_y0 || x < 0) return;
    int r = (y - g_y0) / ROW_H;
    int c = x / CELL_W;
    if (r < 0 || r >= g_rows || c < 0 || c >= g_cols) return;
    *row = r;
    *col = c;
    *ok = 1;
}

/* 屏幕行 row -> 历史序号 serial; 已滚出历史 / 越界时 *ok=0。 */
void WJZKernel_console_serial_at_row(int row, int *serial, int *ok) {
    *ok = 0;
    if (serial) *serial = 0;
    if (row < 0 || row >= g_rows) return;
    /* 屏幕当前画到第 g_cy 行: 正常绘制时 (未回看) 屏幕第 row 行就是
     * 序号 sb_next-1-(g_cy-row)。屏幕满 (g_cy==g_rows-1) 时退化成
     * "最后 g_rows 行"; 清屏/点目录后屏幕未满 (g_cy 很小) 时自动变成
     * "从第 0 行起自上而下", 两种布局都能命中。 */
    int s;
    if (view_off == 0) {
        if (row > g_cy) return;
        s = sb_next - 1 - (g_cy - row);
    } else {
        s = sb_next - 1 - view_off - (g_rows - 1 - row);
    }
    if (s < 0) return;
    if (s < sb_next - sb_count) return;     /* 已被环形缓冲挤出 */
    if (serial) *serial = s;
    *ok = 1;
}

/* 当前活动行的历史序号 (登记可点击条目时取) */
int WJZKernel_console_current_serial(void) { return sb_next - 1; }

/* 滚轮: wheel>0 向上回看旧内容, <0 向下回到最新。只改 view_off 并重画整屏。 */
void WJZKernel_console_wheel(int wheel) {
    if (!g_gfx) return;
    int maxoff = sb_count - g_rows;
    if (maxoff < 0) maxoff = 0;
    if (wheel > 0) view_off += wheel;
    else           view_off -= -wheel;
    if (view_off < 0) view_off = 0;
    if (view_off > maxoff) view_off = maxoff;
    render_view();
}

/* 清空回滚历史与点击登记 (切标签用); 不碰当前屏幕像素。 */
void WJZKernel_console_reset_history(void) {
    sb_reset();
    WJZKernel_click_clear();
}

/* ═══════════════════════════════════════════════════════════════
 *  字符读取: 从键盘事件队列取一个 ASCII 字符
 * ═══════════════════════════════════════════════════════════════ */

char WJZKernel_console_getchar(void) {
    /* 要等人敲键盘了: 把攒着的输出一次性刷到屏幕上。
     * 命令的输出也是这样才被看见的 —— 攒行只影响"多快看到", 不影响顺序。 */
    flush_pending();

    /* 轮到等人了, 光标亮起来; 等的时候每 500ms 闪一次。
     * 这里不能用 input_read (那个是阻塞的, 光标会一直亮着不闪),
     * 改成自己轮询: 没事件就 toggle 一下, 然后 sti; hlt 睡到下一个中断。 */
    s_caret_phase = 1;
    caret_paint();
    uint64_t last_blink = WJZKernel_timer_monotonic_ns();

    for (;;) {
        /* 浏览器模式没有真实的 PS/2 键盘中断泵: 不跑 browser_tick 就既收不到
         * 网页发来的按键, 也不会把终端画面/光标变化推成帧块。 */
        WJZKernel_browser_tick();
        WJZKernel_input_event_t ev;
        if (WJZKernel_input_poll(&ev, 1) == 0) {
            uint64_t now = WJZKernel_timer_monotonic_ns();
            if (now - last_blink >= 500000000ull) {
                last_blink = now;
                s_caret_phase = !s_caret_phase;
                if (s_caret_phase) caret_paint();
                else               caret_erase();
            }
            /* 顺便问一下 USB 键盘 (UTM/QEMU 把输入接在 USB 上) */
            WJZKernel_input_usb_poll();
            if (WJZKernel_input_poll(&ev, 1) == 0) {
                __asm__ volatile("sti; hlt");   /* 键盘/鼠标/时钟中断会叫醒 */
                continue;
            }
        }
        if (ev.type != WJZKERNEL_EVENT_KEY) {
            if (ev.type == WJZKERNEL_EVENT_MOUSE) {
                int32_t mx, my;
                if (ev.mouse.abs) {
                    WJZKernel_cursor_set(ev.mouse.abs_x, ev.mouse.abs_y);
                    mx = ev.mouse.abs_x;
                    my = ev.mouse.abs_y;
                } else {
                    WJZKernel_cursor_move(ev.mouse.dx, ev.mouse.dy);
                    WJZKernel_cursor_position(&mx, &my);
                }
                /* 滚轮: 只改回滚视图, 不参与标签栏/点击条目命中 */
                if (ev.mouse.wheel != 0) {
                    WJZKernel_console_wheel(ev.mouse.wheel);
                    continue;
                }
                WJZKernel_term_mouse(ev.mouse.buttons);   /* 标签栏点击 */
                WJZKernel_click_mouse(mx, my, ev.mouse.buttons); /* 可点击条目 */
            }
            continue;
        }
        if (!ev.key.pressed) continue;
        if (ev.key.ch == 0) continue;          /* 修饰键 / 未映射的键 */
        return ev.key.ch;
    }
}
