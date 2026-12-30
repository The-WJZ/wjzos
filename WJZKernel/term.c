/*
 * term.c — 终端标签栏
 *
 * 屏幕最上面 36 像素是一条标签栏: 每个标签是一块独立的终端画面,
 * 最后面是一个 "+" 方块, 点一下就新开一个终端。
 *
 * 做法:
 *   - console 通过 set_top_inset() 让出顶部 36 像素, 之后的文字/清屏/
 *     滚动都只在下面那块区域里进行, 标签栏不会被擦掉。
 *   - 每个标签保存一份控制台区域的像素快照 + 光标位置 + 未输完的命令
 *     + 当前目录。切换时先把当前标签存下来, 再把目标标签的贴回去。
 *   - shell 的行编辑缓冲区也放在标签里, 所以切回来还能接着输入。
 *
 * 没有帧缓冲 (VGA 文本模式) 时不启用, 仍然是一个单终端。
 */

#include "WJZKernel.h"
#include "fb.h"
#include "font.h"
#include "cursor.h"
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#define BAR_H     36
#define MAX_TABS  4
#define TAB_X0    8
#define TAB_Y     4
#define TAB_W     168
#define TAB_H     28
#define TAB_GAP   4
#define PLUS_W    32
#define TAB_LINE  256

/* 单个标签的画面缓存上限: 1024x768x32 的控制台区域不到 3MB */
#define PER_TAB   (1024u * 4u * 768u)

/* 内存策略: 画面快照改成用到才向堆要 (malloc), 不占 .bss。
 * 启动时只有 1 个标签、没有快照, 内核的静态内存因此从 21MB 降到几 MB;
 * 每多开一个标签才会多占一份 ~3MB 的堆块 (16MB 机器上只够开 1-2 个)。 */

/* 标签栏配色: 深色是默认, 明亮主题由 WJZKernel_term_apply_theme(1) 换掉 */
static uint32_t C_BAR       = 0x1E1E24u;
static uint32_t C_TAB       = 0x282830u;
static uint32_t C_TAB_HOVER = 0x2E2E37u;
static uint32_t C_TAB_ON    = 0x3A3A46u;
static uint32_t C_ACCENT    = 0x1F6FEBu;
static uint32_t C_EDGE      = 0x44444Fu;
static uint32_t C_TEXT      = 0xC8C8D2u;
static uint32_t C_TEXT_ON   = 0xFFFFFFu;

typedef struct {
    int      used;
    int      cx, cy;                /* 光标在控制台里的行列 */
    int      len;                   /* 未输完的命令长度 */
    char     line[TAB_LINE];
    char     cwd[128];
    uint8_t *screen;                /* 控制台区域的压缩快照 (按需 malloc) */
    uint32_t screen_cap;
    uint32_t snap_len;              /* 快照压缩后的字节数, 0 = 没存成 */
} term_tab_t;

static term_tab_t g_tabs[MAX_TABS];
static int g_ok;                    /* 1 = 标签栏可用 */
static int g_light;                 /* 1 = 明亮主题 (文本用黑字白底) */
static int g_count;                 /* 已建标签数 */
static int g_active;
static int g_hover = -2;            /* -2 = 还没算过 */
static int g_prev_down;
static int g_press_hit = -1;

/* VGA 文本模式下的备用行缓冲 */
static char g_fallback_line[TAB_LINE];

/* ── 文字 ────────────────────────────────────────────────────── */

static int utf8_next(const unsigned char *s, uint32_t *cp) {
    if (s[0] < 0x80) { *cp = s[0]; return 1; }
    if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        return 2;
    }
    if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x0F) << 12)
           | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        return 3;
    }
    *cp = '?';
    return 1;
}

static void draw_text(int x, int y, const char *s, uint32_t fg, uint32_t bg) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        uint32_t cp;
        int n = utf8_next(p, &cp);
        if (cp < 0x80) {
            const uint8_t *g = WJZKernel_font_ascii((uint8_t)cp);
            if (g) WJZKernel_fb_blit_1bpp((uint32_t)x, (uint32_t)y, g, 8, 16, fg, bg);
            x += 8;
        } else {
            const uint8_t *g = WJZKernel_font_cjk(cp);
            if (g) WJZKernel_fb_blit_1bpp((uint32_t)x, (uint32_t)y, g, 16, 16, fg, bg);
            x += 16;
        }
        p += n;
    }
}

/* ── 标签栏绘制 ──────────────────────────────────────────────── */

static void tab_label(int i, char *out) {
    /* "终端 N" */
    static const char zh[] = "\xE7\xBB\x88\xE7\xAB\xAF";   /* 终端 */
    int n = 0;
    for (int k = 0; k < 6; k++) out[n++] = zh[k];
    out[n++] = ' ';
    out[n++] = (char)('1' + i);
    out[n]   = '\0';
}

static void draw_bar(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) return;

    WJZKernel_fb_fill(0, 0, fb->width, BAR_H, C_BAR);

    for (int i = 0; i < g_count; i++) {
        int x = TAB_X0 + i * (TAB_W + TAB_GAP);
        int on = (i == g_active);
        int hover = (g_hover == i) && !on;
        uint32_t bg = on ? C_TAB_ON : (hover ? C_TAB_HOVER : C_TAB);

        WJZKernel_fb_fill(x, TAB_Y, TAB_W, TAB_H, bg);
        WJZKernel_fb_fill(x, TAB_Y, TAB_W, 1, C_EDGE);
        WJZKernel_fb_fill(x, TAB_Y + TAB_H - 1, TAB_W, 1, C_EDGE);
        WJZKernel_fb_fill(x, TAB_Y, 1, TAB_H, C_EDGE);
        WJZKernel_fb_fill(x + TAB_W - 1, TAB_Y, 1, TAB_H, C_EDGE);
        if (on) WJZKernel_fb_fill(x, TAB_Y + TAB_H - 2, TAB_W, 2, C_ACCENT);

        char lab[16];
        tab_label(i, lab);
        draw_text(x + 14, TAB_Y + (TAB_H - 16) / 2, lab,
                  on ? C_TEXT_ON : C_TEXT, bg);
    }

    /* "+" 方块: 紧跟在最后一个标签右边 */
    if (g_ok) {
        int px = TAB_X0 + g_count * (TAB_W + TAB_GAP);
        int hover = (g_hover == g_count);
        uint32_t bg = hover ? C_TAB_HOVER : C_TAB;

        WJZKernel_fb_fill(px, TAB_Y, PLUS_W, TAB_H, bg);
        WJZKernel_fb_fill(px, TAB_Y, PLUS_W, 1, C_EDGE);
        WJZKernel_fb_fill(px, TAB_Y + TAB_H - 1, PLUS_W, 1, C_EDGE);
        WJZKernel_fb_fill(px, TAB_Y, 1, TAB_H, C_EDGE);
        WJZKernel_fb_fill(px + PLUS_W - 1, TAB_Y, 1, TAB_H, C_EDGE);
        draw_text(px + (PLUS_W - 8) / 2, TAB_Y + (TAB_H - 16) / 2,
                  "+", hover ? C_TEXT_ON : C_TEXT, bg);
    }
}

static void refresh_bar(void) {
    WJZKernel_cursor_hide();
    draw_bar();
    WJZKernel_cursor_show();
}

/* ── 画面保存 / 恢复 ─────────────────────────────────────────── */

static void save_tab(int i) {
    term_tab_t *t = &g_tabs[i];
    if (!t->used || !WJZKernel_fb_get()) return;

    if (!t->screen) {
        t->screen = (uint8_t *)malloc(WJZKernel_snap_cap());
        t->screen_cap = t->screen ? WJZKernel_snap_cap() : 0;
    }
    if (!t->screen) return;                  /* 堆不够: 这个标签先不存画面 */

    int n = WJZKernel_snap_encode(t->screen, t->screen_cap, BAR_H);
    t->snap_len = (n > 0) ? (uint32_t)n : 0;
    WJZKernel_console_get_cursor(&t->cx, &t->cy);
    WJZKernel_shell_cwd_get(t->cwd, (int)sizeof(t->cwd));
}

static void load_tab(int i) {
    term_tab_t *t = &g_tabs[i];

    if (!t->screen || !t->snap_len) {        /* 没存过: 清屏, 不要贴脏数据 */
        WJZKernel_console_clear();
        WJZKernel_console_set_cursor(0, 0);
        WJZKernel_shell_set_cwd(t->cwd);
        return;
    }
    if (WJZKernel_snap_decode(t->screen, t->snap_len, BAR_H) != 0) {
        WJZKernel_console_clear();
        WJZKernel_console_set_cursor(0, 0);
    } else {
        WJZKernel_console_set_cursor(t->cx, t->cy);
    }
    WJZKernel_shell_set_cwd(t->cwd);
}

static void switch_to(int idx) {
    if (!g_ok || idx < 0 || idx >= g_count || idx == g_active) return;

    WJZKernel_cursor_hide();
    save_tab(g_active);
    g_active = idx;
    load_tab(idx);
    /* 画面快照换了: 历史回滚缓冲与旧可点击条目一并失效, 避免跨标签串历史 */
    WJZKernel_console_reset_history();
    draw_bar();
    WJZKernel_cursor_show();
}

static void create_tab(void) {
    if (!g_ok || g_count >= MAX_TABS) return;

    WJZKernel_cursor_hide();
    save_tab(g_active);

    int idx = g_count++;
    term_tab_t *t = &g_tabs[idx];
    t->used = 1;
    t->cx = 0;
    t->cy = 0;
    t->len = 0;
    t->line[0] = '\0';
    t->screen = NULL;
    t->screen_cap = 0;
    t->snap_len = 0;
    strcpy(t->cwd, "/");

    g_active = idx;
    WJZKernel_console_clear();              /* 只清控制台区域 (同时清历史缓冲) */
    WJZKernel_console_reset_history();
    WJZKernel_console_set_cursor(0, 0);
    WJZKernel_shell_set_cwd("/");

    WJZKernel_console_set_color(g_light ? 0 : COL_LIGHTGRAY, g_light ? 15 : 0);
    WJZKernel_console_printf("\n  新终端 %d  (共 %d 个, 最多 %d 个)\n\n",
                             idx + 1, g_count, MAX_TABS);
    WJZKernel_shell_prompt();

    draw_bar();
    WJZKernel_cursor_show();
}

/* ── 命中判定 ────────────────────────────────────────────────── */

/* 返回 0..g_count-1 = 某个标签, g_count = "+", -1 = 空白 */
static int hit_test(int mx, int my) {
    if (my < TAB_Y || my >= TAB_Y + TAB_H) return -1;

    for (int i = 0; i < g_count; i++) {
        int x = TAB_X0 + i * (TAB_W + TAB_GAP);
        if (mx >= x && mx < x + TAB_W) return i;
    }
    int px = TAB_X0 + g_count * (TAB_W + TAB_GAP);
    if (mx >= px && mx < px + PLUS_W) return g_count;
    return -1;
}

/* ── 对外接口 ────────────────────────────────────────────────── */

void WJZKernel_term_init(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();

    g_ok = 0;
    g_count = 0;
    g_active = 0;
    g_hover = -2;
    g_prev_down = 0;
    g_press_hit = -1;

    if (!fb || !fb->valid || fb->bpp < 24) return;
    if ((uint64_t)fb->pitch * fb->height > PER_TAB) return;   /* 分辨率太大 */

    WJZKernel_console_set_top_inset(BAR_H);
    if (WJZKernel_console_top_inset() != BAR_H) return;

    g_ok = 1;
    g_count = 1;
    g_active = 0;

    term_tab_t *t = &g_tabs[0];
    t->used = 1;
    t->cx = 0;
    t->cy = 0;
    t->len = 0;
    t->line[0] = '\0';
    t->screen = NULL;
    t->screen_cap = 0;
    t->snap_len = 0;
    strcpy(t->cwd, "/");

    draw_bar();
}

void WJZKernel_term_mouse(uint32_t buttons) {
    if (!g_ok) return;

    int32_t cx = 0, cy = 0;
    if (!WJZKernel_cursor_position(&cx, &cy)) return;

    int hit = hit_test((int)cx, (int)cy);
    if (hit != g_hover) {
        g_hover = hit;
        refresh_bar();
    }

    int down = (buttons & 1) ? 1 : 0;
    if (down && !g_prev_down) g_press_hit = hit;      /* 按下 */
    if (!down && g_prev_down) {                       /* 抬起 */
        if (g_press_hit == hit && hit >= 0) {
            if (hit < g_count) switch_to(hit);
            else create_tab();
        }
        g_press_hit = -1;
    }
    g_prev_down = down;
}

char *WJZKernel_term_line(void) {
    if (g_ok) return g_tabs[g_active].line;
    return g_fallback_line;
}

int *WJZKernel_term_len(void) {
    if (g_ok) return &g_tabs[g_active].len;
    static int fb_len;
    return &fb_len;
}

/* 明亮/深色两套标签栏配色。light=1 是浅底深字, 0 回到默认深色。 */
void WJZKernel_term_apply_theme(int light) {
    g_light = light ? 1 : 0;
    if (light) {
        C_BAR       = 0xF3F3F3u;
        C_TAB       = 0xE9E9EFu;
        C_TAB_HOVER = 0xDCDCE4u;
        C_TAB_ON    = 0xFFFFFFu;
        C_ACCENT    = 0x0078D4u;
        C_EDGE      = 0xC9C9D2u;
        C_TEXT      = 0x2A2A32u;
        C_TEXT_ON   = 0x101016u;
    } else {
        C_BAR       = 0x1E1E24u;
        C_TAB       = 0x282830u;
        C_TAB_HOVER = 0x2E2E37u;
        C_TAB_ON    = 0x3A3A46u;
        C_ACCENT    = 0x1F6FEBu;
        C_EDGE      = 0x44444Fu;
        C_TEXT      = 0xC8C8D2u;
        C_TEXT_ON   = 0xFFFFFFu;
    }
    if (g_ok) draw_bar();
}

/* 当前是不是明亮主题 (shell 打欢迎横幅时按它选背景色) */
int WJZKernel_term_theme_is_light(void) {
    return g_light;
}
