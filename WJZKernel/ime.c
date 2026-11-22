/*
 * ime.c — 中文输入法 (libchewing 0.5.1, 简体/汉语拼音)
 *
 * 工作方式:
 *   - 终端 read_line() 把每个键先喂给 WJZKernel_ime_feed()
 *   - Ctrl+Space 开/关输入法
 *   - 打开后: 可打印字符送进 libchewing, 它自己维护拼音串和候选
 *   - 输入法提交的 UTF-8 字节进 pending 队列, read_line 逐字节取走
 *     当普通字符插入命令行
 *   - 候选窗画在控制台区顶部, 画之前把底下的像素存下来, 关掉时还原
 */

#include "WJZKernel.h"
#include "fb.h"
#include "font.h"
#include "cursor.h"
#include "chewing.h"

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>

#define IME_BOX_W      760
#define IME_BOX_H      84
#define IME_MARGIN     8
#define IME_FG         0xFFFFFF
#define IME_BG         0x203050
#define IME_BORDER     0x80C0FF
#define IME_PREEDIT_FG 0xFFE080
#define IME_HINT_FG    0xA0C0E0

#define PENDING_MAX    256

static ChewingContext *g_ctx;
static int  g_enabled;                    /* Ctrl+Space 打开 */
static char g_pending[PENDING_MAX];
static int  g_pend_pos, g_pend_len;

#define RAW_MAX        64
static char g_raw[RAW_MAX];               /* 还没出汉字时原样记下的按键 */
static int  g_raw_len;

/* 候选窗: 位置 + 保存的底图 */
static uint32_t *g_saved;
static int g_box_x, g_box_y, g_box_w, g_box_h;
static int g_box_visible;

/* ── 画字 ───────────────────────────────────────────────────── */

typedef struct {
    int x, y;
} pen_t;

static void draw_glyph(pen_t *p, const uint8_t *g, int gw, int gh, uint32_t fg) {
    WJZKernel_fb_blit_1bpp((uint32_t)p->x, (uint32_t)p->y, g, (uint32_t)gw,
                           (uint32_t)gh, fg, IME_BG);
    p->x += gw;
}

/* 画一段 UTF-8, 返回结束的 x 坐标 */
static int draw_utf8(pen_t *p, const char *s, uint32_t fg) {
    const unsigned char *u = (const unsigned char *)s;
    while (*u) {
        uint32_t cp;
        int need;
        if (*u < 0x80) { cp = *u++; need = 0; }
        else if ((*u & 0xE0) == 0xC0) { cp = *u++ & 0x1F; need = 1; }
        else if ((*u & 0xF0) == 0xE0) { cp = *u++ & 0x0F; need = 2; }
        else if ((*u & 0xF8) == 0xF0) { cp = *u++ & 0x07; need = 3; }
        else { u++; continue; }

        for (int i = 0; i < need && *u; i++) cp = (cp << 6) | (*u++ & 0x3F);

        if (cp < 0x80) {
            const uint8_t *g = WJZKernel_font_ascii((uint8_t)cp);
            if (!g) g = WJZKernel_font_ascii('?');
            if (g) draw_glyph(p, g, 8, 16, fg);
            else p->x += 8;
        } else {
            const uint8_t *g = WJZKernel_font_cjk(cp);
            if (g) draw_glyph(p, g, 16, 16, fg);
            else p->x += 16;
        }
    }
    return p->x;
}

/* ── 候选窗 ─────────────────────────────────────────────────── */

static void box_capture(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) return;

    g_box_w = (int)fb->width - IME_MARGIN * 2;
    if (g_box_w > IME_BOX_W) g_box_w = IME_BOX_W;
    g_box_h = IME_BOX_H;
    g_box_x = IME_MARGIN;
    g_box_y = WJZKernel_console_top_inset() + IME_MARGIN;

    if (g_box_y + g_box_h > (int)fb->height) g_box_y = (int)fb->height - g_box_h;
    if (g_box_y < 0) g_box_y = 0;

    if (!g_saved) g_saved = malloc((size_t)g_box_w * (size_t)g_box_h * 4);
    if (!g_saved) return;

    for (int y = 0; y < g_box_h; y++)
        for (int x = 0; x < g_box_w; x++)
            g_saved[y * g_box_w + x] =
                WJZKernel_fb_getpixel((uint32_t)(g_box_x + x), (uint32_t)(g_box_y + y));
}

static void box_restore(void) {
    if (!g_box_visible || !g_saved) return;
    for (int y = 0; y < g_box_h; y++)
        for (int x = 0; x < g_box_w; x++)
            WJZKernel_fb_putpixel((uint32_t)(g_box_x + x), (uint32_t)(g_box_y + y),
                                  g_saved[y * g_box_w + x]);
    g_box_visible = 0;
}

static int composing(void) {
    if (!g_ctx || !g_enabled) return 0;
    /* 拼音还没拼完时 buffer 是空的, 但 bopomofoBuf 里有 nihao 这样的键串,
     * 所以三者都要看, 否则空格会被当成普通空格交给终端。 */
    return chewing_buffer_Len(g_ctx) > 0 || chewing_cand_TotalChoice(g_ctx) > 0
        || chewing_bopomofo_Check(g_ctx);
}

static void draw_box(void) {
    if (!g_ctx || !composing()) { box_restore(); return; }

    WJZKernel_cursor_hide();
    if (!g_box_visible) {
        box_capture();
        g_box_visible = 1;
    }

    int x0 = g_box_x, y0 = g_box_y, w = g_box_w, h = g_box_h;
    WJZKernel_fb_fill((uint32_t)x0, (uint32_t)y0, (uint32_t)w, (uint32_t)h, IME_BG);
    WJZKernel_fb_fill((uint32_t)x0, (uint32_t)y0, (uint32_t)w, 1, IME_BORDER);
    WJZKernel_fb_fill((uint32_t)x0, (uint32_t)(y0 + h - 1), (uint32_t)w, 1, IME_BORDER);
    WJZKernel_fb_fill((uint32_t)x0, (uint32_t)y0, 1, (uint32_t)h, IME_BORDER);
    WJZKernel_fb_fill((uint32_t)(x0 + w - 1), (uint32_t)y0, 1, (uint32_t)h, IME_BORDER);

    pen_t pen = { x0 + 6, y0 + 4 };

    const char *pre = chewing_bopomofo_String_static(g_ctx);
    if (pre && *pre) {
        draw_utf8(&pen, pre, IME_PREEDIT_FG);
        pen.x += 12;
    }

    const char *buf = chewing_buffer_String_static(g_ctx);
    if (buf && *buf) {
        draw_utf8(&pen, buf, IME_FG);
        pen.x += 12;
    }

    const char *aux = chewing_aux_String_static(g_ctx);
    if (chewing_aux_Check(g_ctx) && aux && *aux) draw_utf8(&pen, aux, IME_HINT_FG);

    int total = chewing_cand_TotalChoice(g_ctx);
    if (total > 0) {
        int per = chewing_cand_ChoicePerPage(g_ctx);
        int page = chewing_cand_CurrentPage(g_ctx);
        int n_page = chewing_cand_TotalPage(g_ctx);
        int first = page * per;
        int last = first + per;
        if (last > total) last = total;

        pen.x = x0 + 6;
        pen.y = y0 + 24;
        int line_right = x0 + w - 6;

        for (int i = first; i < last; i++) {
            char num[4] = { (char)('1' + (i - first)), '.', ' ', '\0' };
            if (i - first >= 9) num[0] = '*';
            if (pen.x + 24 > line_right) { pen.x = x0 + 6; pen.y += 18; if (pen.y + 16 > y0 + h) break; }
            draw_utf8(&pen, num, IME_HINT_FG);
            draw_utf8(&pen, chewing_cand_string_by_index_static(g_ctx, i), IME_FG);
            pen.x += 10;
        }

        pen.x = x0 + 6;
        pen.y = y0 + h - 22;
        char pageinfo[48];
        snprintf(pageinfo, sizeof pageinfo, "第 %d/%d 页  空格/数字选择  Esc 取消",
                 page + 1, n_page > 0 ? n_page : 1);
        draw_utf8(&pen, pageinfo, IME_HINT_FG);
    }

    WJZKernel_cursor_show();
}

/* ── 提交结果 ───────────────────────────────────────────────── */

static void pull_commit(void) {
    if (!g_ctx || !chewing_commit_Check(g_ctx)) return;

    const char *s = chewing_commit_String_static(g_ctx);
    if (!s) return;

    while (*s && g_pend_len < PENDING_MAX) g_pending[g_pend_len++] = *s++;
}

int WJZKernel_ime_pending(void) {
    if (g_pend_pos >= g_pend_len) {
        g_pend_pos = g_pend_len = 0;
        return 0;
    }
    return (unsigned char)g_pending[g_pend_pos++];
}

/* ── 按键 ───────────────────────────────────────────────────── */

static void ime_apply_config(void);

static void compose_reset(void) {
    if (!g_ctx) return;
    chewing_Reset(g_ctx);
    ime_apply_config();
    /* chewing_Reset 只清内部数据, 不清 ctx->output; 空着按一次退格能让
     * libchewing 重新生成输出, 否则 buffer/候选窗还显示上一次的内容。 */
    chewing_handle_Backspace(g_ctx);
}

static void ime_reset(void) {
    if (!g_ctx) return;
    compose_reset();
    g_pend_pos = g_pend_len = 0;
    g_raw_len = 0;
}

int WJZKernel_ime_feed(int key) {
    /* Ctrl+Space: 开/关 */
    if (key == WJZKERNEL_KEY_CTRL_SPACE) {
        if (!g_ctx) {
            WJZKernel_console_puts("[输入法] 初始化失败\n");
            return 0;
        }
        g_enabled = !g_enabled;
        ime_reset();
        if (!g_enabled) box_restore();
        g_pend_pos = g_pend_len = 0;
        return 0;
    }

    if (!g_ctx || !g_enabled) return key;
    if (g_pend_len > g_pend_pos) return key;   /* 先把待插入的字吐完 */

    int handled = 1;
    int was_composing = composing();
    int has_cand = chewing_cand_TotalChoice(g_ctx) > 0;

    if (key == '\n' || key == '\r') {
        /* 候选打开时先选中第一个, 再把整句提交给终端 */
        if (has_cand) chewing_handle_Default(g_ctx, '1');
        if (was_composing) {
            if (!has_cand && chewing_buffer_Len(g_ctx) == 0 && g_raw_len > 0) {
                /* 一个汉字都还没出: 把打过的字母原样送回命令行, 再补回车,
                 * 这样输入法开着也能直接敲英文命令 */
                int n = g_raw_len, i;
                compose_reset();
                g_pend_pos = g_pend_len = 0;
                g_raw_len = 0;
                for (i = 0; i < n && g_pend_len < PENDING_MAX; i++)
                    g_pending[g_pend_len++] = g_raw[i];
                if (g_pend_len < PENDING_MAX) g_pending[g_pend_len++] = '\n';
                box_restore();
                return 0;
            }
            chewing_handle_Enter(g_ctx);
        } else {
            handled = 0;
        }
    } else if (key == '\b' || key == 127) {
        if (was_composing) chewing_handle_Backspace(g_ctx);
        else handled = 0;
    } else if (key == 27) {                    /* Esc: 整个取消, 不把字送上屏 */
        if (was_composing) ime_reset();
        else handled = 0;
    } else if (key == ' ') {
        /* 有候选列表时空格 = 选第一个; 还没出汉字时当普通空格 */
        if (has_cand) chewing_handle_Default(g_ctx, '1');
        else if (chewing_buffer_Len(g_ctx) == 0) {
            if (g_raw_len < RAW_MAX - 1) g_raw[g_raw_len++] = ' ';
            compose_reset();
        } else chewing_handle_Space(g_ctx);
    } else if (key == '\t') {
        handled = 0;
    } else if (key >= 0x20 && key < 0x7F) {
        chewing_handle_Default(g_ctx, key);
        if (chewing_buffer_Len(g_ctx) == 0 &&
            chewing_cand_TotalChoice(g_ctx) == 0 &&
            g_raw_len < RAW_MAX - 1)
            g_raw[g_raw_len++] = (char)key;
    } else {
        handled = 0;
    }

    if (chewing_buffer_Len(g_ctx) > 0 || chewing_cand_TotalChoice(g_ctx) > 0)
        g_raw_len = 0;                         /* 已经出汉字了, 不再回放字母 */

    /* 只有真的喂给 libchewing 的键才取提交结果。否则 commitBuf 里上一次的
     * 内容会被再取一遍, 同一个词会重复插进命令行。 */
    if (handled) pull_commit();
    if (g_pend_len > g_pend_pos) {
        box_restore();                          /* 让终端把字回显出来 */
    } else {
        draw_box();
    }

    return handled ? 0 : key;
}

/* ── 初始化 ─────────────────────────────────────────────────── */

static void ime_apply_config(void) {
    if (!g_ctx) return;
    /* chewing_Reset() 会把 bopomofoData 清零, 键盘类型随之回到 KB_DEFAULT,
     * 所以每次 reset 之后都要重新设置一次。 */
    chewing_set_KBType(g_ctx, chewing_KBStr2Num("KB_HANYU_PINYIN"));
    chewing_set_candPerPage(g_ctx, 9);
    chewing_set_maxChiSymbolLen(g_ctx, 16);
    chewing_set_spaceAsSelection(g_ctx, 1);
}

int WJZKernel_ime_init(void) {
    __asm__ volatile("cli");
    g_ctx = chewing_new2("/", "/uhash.dat", NULL, NULL);
    __asm__ volatile("sti");
    if (!g_ctx) {
        WJZKernel_console_puts("[输入法] libchewing 初始化失败\n");
        return -1;
    }

    ime_apply_config();

    g_enabled = 0;
    g_box_visible = 0;
    return 0;
}

int WJZKernel_ime_active(void) {
    return g_enabled;
}
