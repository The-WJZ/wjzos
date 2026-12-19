/*
 * dialog.c — 帧缓冲上的系统通用弹窗
 *
 * 系统里所有"要用户点一下才好"的界面都走这里:
 *   WJZKernel_dialog()       模态弹窗 (标题 + 正文 + 1~2 个按钮)
 *   WJZKernel_dialog_busy()  只有标题和正文的等待框 (联网检查时用)
 *   WJZKernel_toast()        屏幕底部的短提示, 停一会儿自己消失
 *
 * 画法跟 settings.c 同一套: 8x16 点阵字模按 scale 放大, 颜色 0x00RRGGBB。
 * 弹窗只负责画和收输入, 退出后由调用方重画自己的页面 —— 内核里没有
 * 窗口系统, 也就没有"自动恢复被盖住的背景"这回事。
 */

#include "WJZKernel.h"
#include "fb.h"
#include "font.h"
#include "cursor.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t card, stroke, text, sub, accent, accent_text, shadow;
} DPal;

static DPal d_pal(int dark) {
    DPal p;
    if (dark) {
        p.card = 0x2B2B2B; p.stroke = 0x454545; p.text = 0xF3F3F3;
        p.sub = 0xA0A0AA;  p.accent = 0x4CC2FF; p.accent_text = 0x101010;
        p.shadow = 0x08080C;
    } else {
        p.card = 0xFFFFFF; p.stroke = 0xD6D6DC; p.text = 0x1A1A1A;
        p.sub = 0x62626A;  p.accent = 0x0078D4; p.accent_text = 0xFFFFFF;
        /* 背景已经被压暗了, 阴影再画浅灰就成了一圈亮框, 只能用近黑 */
        p.shadow = 0x000000;
    }
    return p;
}

/* ── 点阵字 ─────────────────────────────────────────────────── */

static int d_utf8_next(const unsigned char *s, uint32_t *cp) {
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
    if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 &&
        (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(s[0] & 0x07) << 18)
           | ((uint32_t)(s[1] & 0x3F) << 12)
           | ((uint32_t)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        return 4;
    }
    *cp = '?';
    return 1;
}

static int d_cp_w(uint32_t cp, int scale) { return (cp < 0x80 ? 8 : 16) * scale; }

static void d_text(int x, int y, const char *s, int scale, uint32_t fg, uint32_t bg) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        uint32_t cp;
        int n = d_utf8_next(p, &cp);
        const uint8_t *g;
        int gw;
        if (cp < 0x80) { g = WJZKernel_font_ascii((uint8_t)cp); gw = 8; }
        else           { g = WJZKernel_font_cjk(cp);            gw = 16; }
        if (!g) { g = WJZKernel_font_ascii('?'); gw = 8; }
        for (int gy = 0; gy < 16 && g; gy++) {
            for (int gx = 0; gx < gw; gx++) {
                int on = (g[gy * ((gw + 7) / 8) + (gx >> 3)] >> (7 - (gx & 7))) & 1;
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++)
                        WJZKernel_fb_putpixel((uint32_t)(x + gx * scale + sx),
                                              (uint32_t)(y + gy * scale + sy),
                                              on ? fg : bg);
            }
        }
        x += d_cp_w(cp, scale);
        p += n;
    }
}

static int d_text_w(const char *s, int scale) {
    const unsigned char *p = (const unsigned char *)s;
    int w = 0;
    while (*p) {
        uint32_t cp;
        int n = d_utf8_next(p, &cp);
        w += d_cp_w(cp, scale);
        p += n;
    }
    return w;
}

static void d_fill(int x, int y, int w, int h, uint32_t c) {
    WJZKernel_fb_fill((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, c);
}

/* 弹窗底下的页面压暗一档: 白底弹窗浮在同样亮的页面上, 看起来只是
 * 两张纸叠着, 分不出哪个能点。压暗后由调用方重画自己的页面恢复。 */
static void d_dim_bg(WJZKernel_FB *fb) {
    WJZKernel_fb_dim(0, 0, fb->width, fb->height, 58, 100);
}

/* ── 正文折行 (按像素宽度硬断, 中文没有空格可依) ─────────────── */

#define DLG_LINES 14
#define DLG_LINE_CHARS 160

static int wrap_body(const char *body, char lines[DLG_LINES][DLG_LINE_CHARS], int maxw) {
    int n = 0, len = 0, w = 0;
    const unsigned char *p = (const unsigned char *)body;
    if (n < DLG_LINES) lines[0][0] = 0;

    while (*p && n < DLG_LINES) {
        uint32_t cp;
        int adv = d_utf8_next(p, &cp);
        if (cp == '\r') { p += adv; continue; }
        if (cp == '\n') {
            lines[n][len] = 0;
            n++; len = 0; w = 0;
            if (n < DLG_LINES) lines[n][0] = 0;
            p += adv;
            continue;
        }
        int cw = d_cp_w(cp, 1);
        if (w + cw > maxw && len > 0) {
            lines[n][len] = 0;
            n++; len = 0; w = 0;
            if (n >= DLG_LINES) break;
            lines[n][0] = 0;
        }
        for (int k = 0; k < adv && len < DLG_LINE_CHARS - 1; k++)
            lines[n][len++] = (char)p[k];
        lines[n][len] = 0;
        w += cw;
        p += adv;
    }
    if (len > 0 && n < DLG_LINES) { lines[n][len] = 0; n++; }
    return n > 0 ? n : 1;
}

/* ── 弹窗本体 ───────────────────────────────────────────────── */

#define DLG_W      560
#define DLG_PAD    24
#define DLG_LH     22
#define DLG_BTNH   36
#define DLG_BTNW   104

int WJZKernel_dialog(const char *title, const char *body,
                     const char *btn1, const char *btn2,
                     const char *hotword, int dark, int *hot_clicks) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) {
        /* 没有图形模式就退回控制台, 至少别把流程卡住 */
        WJZKernel_console_printf("  [%s] %s\n", title, body);
        return WJZ_DLG_PRIMARY;
    }

    DPal c = d_pal(dark);
    char lines[DLG_LINES][DLG_LINE_CHARS];
    int pw = DLG_W;
    if ((int)fb->width < pw + 80) pw = (int)fb->width - 80;
    if (pw < 280) pw = 280;

    int nlines = wrap_body(body, lines, pw - DLG_PAD * 2);
    int ph = DLG_PAD + 34 + 12 + nlines * DLG_LH + 18 + DLG_BTNH + DLG_PAD;

    int px = ((int)fb->width - pw) / 2;
    int py = ((int)fb->height - ph) / 2;

    int b1x = px + pw - DLG_PAD - DLG_BTNW;
    int b2x = b1x - 10 - DLG_BTNW;
    int by  = py + ph - DLG_PAD - DLG_BTNH;

    /* 热词矩形: 正文里第一次出现 hotword 的位置 */
    int hx = 0, hy = 0, hw = 0, hh = 0, has_hot = 0;

    WJZKernel_cursor_hide();
    d_dim_bg(fb);
    /* 阴影 + 面板 + 描边 */
    d_fill(px + 5, py + 5, pw, ph, c.shadow);
    d_fill(px, py, pw, ph, c.card);
    d_fill(px, py, pw, 1, c.stroke);
    d_fill(px, py + ph - 1, pw, 1, c.stroke);
    d_fill(px, py, 1, ph, c.stroke);
    d_fill(px + pw - 1, py, 1, ph, c.stroke);

    d_text(px + DLG_PAD, py + DLG_PAD, title, 2, c.text, c.card);

    int ty = py + DLG_PAD + 34 + 12;
    for (int i = 0; i < nlines; i++) {
        d_text(px + DLG_PAD, ty + i * DLG_LH, lines[i], 1, c.sub, c.card);
        if (hotword && hotword[0] && !has_hot) {
            const char *q = strstr(lines[i], hotword);
            if (q) {
                hx = px + DLG_PAD;
                hy = ty + i * DLG_LH;
                hw = pw - DLG_PAD * 2;   /* 整行都能点, 不用瞄准两个字 */
                hh = 18;
                has_hot = 1;
            }
        }
    }

    /* 按钮: 有第二个就并排, 否则只画主按钮 */
    if (btn2 && btn2[0]) {
        d_fill(b2x, by, DLG_BTNW, DLG_BTNH, c.card);
        d_fill(b2x, by, DLG_BTNW, 1, c.stroke);
        d_fill(b2x, by + DLG_BTNH - 1, DLG_BTNW, 1, c.stroke);
        d_fill(b2x, by, 1, DLG_BTNH, c.stroke);
        d_fill(b2x + DLG_BTNW - 1, by, 1, DLG_BTNH, c.stroke);
        int tw = d_text_w(btn2, 1);
        d_text(b2x + (DLG_BTNW - tw) / 2, by + 10, btn2, 1, c.text, c.card);
    }
    d_fill(b1x, by, DLG_BTNW, DLG_BTNH, c.accent);
    {
        int tw = d_text_w(btn1, 1);
        d_text(b1x + (DLG_BTNW - tw) / 2, by + 10, btn1, 1, c.accent_text, c.accent);
    }
    WJZKernel_cursor_show();

    int hits = hot_clicks ? *hot_clicks : 0;
    int prev = 0;
    for (;;) {
        WJZKernel_input_event_t ev;
        WJZKernel_input_read(&ev);

        if (ev.type == WJZKERNEL_EVENT_MOUSE) {
            if (ev.mouse.abs) WJZKernel_cursor_set(ev.mouse.abs_x, ev.mouse.abs_y);
            else               WJZKernel_cursor_move(ev.mouse.dx, ev.mouse.dy);

            uint32_t btn = ev.mouse.buttons;
            if (!prev && (btn & 1)) {
                int32_t mx = 0, my = 0;
                WJZKernel_cursor_position(&mx, &my);

                if (mx >= b1x && mx < b1x + DLG_BTNW && my >= by && my < by + DLG_BTNH) {
                    if (hot_clicks) *hot_clicks = hits;
                    return WJZ_DLG_PRIMARY;
                }
                if (btn2 && btn2[0] &&
                    mx >= b2x && mx < b2x + DLG_BTNW && my >= by && my < by + DLG_BTNH) {
                    if (hot_clicks) *hot_clicks = hits;
                    return WJZ_DLG_SECONDARY;
                }
                if (has_hot && mx >= hx && mx < hx + hw && my >= hy && my < hy + hh) {
                    hits++;
                    if (hot_clicks) *hot_clicks = hits;
                    if (hits >= 3) return WJZ_DLG_HOT;
                }
            }
            prev = (int)btn;
        } else if (ev.type == WJZKERNEL_EVENT_KEY) {
            if (!ev.key.pressed) continue;
            unsigned char ch = (unsigned char)ev.key.ch;
            if (ch == 27) return WJZ_DLG_CLOSED;
            if (ch == '\n' || ch == '\r' || ch == ' ') {
                if (hot_clicks) *hot_clicks = hits;
                return WJZ_DLG_PRIMARY;
            }
        }
    }
}

void WJZKernel_dialog_busy(const char *title, const char *body, int dark) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) {
        WJZKernel_console_printf("  [%s] %s\n", title, body);
        return;
    }

    DPal c = d_pal(dark);
    char lines[DLG_LINES][DLG_LINE_CHARS];
    int pw = DLG_W;
    if ((int)fb->width < pw + 80) pw = (int)fb->width - 80;
    if (pw < 280) pw = 280;

    int nlines = wrap_body(body, lines, pw - DLG_PAD * 2);
    int ph = DLG_PAD + 34 + 12 + nlines * DLG_LH + DLG_PAD;

    int px = ((int)fb->width - pw) / 2;
    int py = ((int)fb->height - ph) / 2;

    WJZKernel_cursor_hide();
    d_dim_bg(fb);
    d_fill(px + 5, py + 5, pw, ph, c.shadow);
    d_fill(px, py, pw, ph, c.card);
    d_fill(px, py, pw, 1, c.stroke);
    d_fill(px, py + ph - 1, pw, 1, c.stroke);
    d_fill(px, py, 1, ph, c.stroke);
    d_fill(px + pw - 1, py, 1, ph, c.stroke);
    d_text(px + DLG_PAD, py + DLG_PAD, title, 2, c.text, c.card);
    int ty = py + DLG_PAD + 34 + 12;
    for (int i = 0; i < nlines; i++)
        d_text(px + DLG_PAD, ty + i * DLG_LH, lines[i], 1, c.sub, c.card);
    WJZKernel_cursor_show();
}

/* ── 带进度条的等待框 ───────────────────────────────────────── */

/* 进度框一秒要重画好几次, 背景只能压暗一次; 下一轮从 0% 重新开始时再压 */
static int s_prog_dimmed = 0;

void WJZKernel_dialog_progress(const char *title, const char *body,
                               int percent, int dark) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) {
        WJZKernel_console_printf("  [%s] %s %d%%\n", title, body, percent);
        return;
    }
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;

    DPal c = d_pal(dark);
    char lines[DLG_LINES][DLG_LINE_CHARS];
    int pw = DLG_W;
    if ((int)fb->width < pw + 80) pw = (int)fb->width - 80;
    if (pw < 280) pw = 280;

    int nlines = wrap_body(body, lines, pw - DLG_PAD * 2);
    int ph = DLG_PAD + 34 + 12 + nlines * DLG_LH + 14 + 10 + 6 + 16 + DLG_PAD;

    int px = ((int)fb->width - pw) / 2;
    int py = ((int)fb->height - ph) / 2;

    WJZKernel_cursor_hide();
    if (percent == 0) s_prog_dimmed = 0;
    if (!s_prog_dimmed) { d_dim_bg(fb); s_prog_dimmed = 1; }
    d_fill(px + 5, py + 5, pw, ph, c.shadow);
    d_fill(px, py, pw, ph, c.card);
    d_fill(px, py, pw, 1, c.stroke);
    d_fill(px, py + ph - 1, pw, 1, c.stroke);
    d_fill(px, py, 1, ph, c.stroke);
    d_fill(px + pw - 1, py, 1, ph, c.stroke);

    d_text(px + DLG_PAD, py + DLG_PAD, title, 2, c.text, c.card);

    int ty = py + DLG_PAD + 34 + 12;
    for (int i = 0; i < nlines; i++)
        d_text(px + DLG_PAD, ty + i * DLG_LH, lines[i], 1, c.sub, c.card);

    int bx = px + DLG_PAD;
    int bw = pw - DLG_PAD * 2;
    int by = ty + nlines * DLG_LH + 14;
    d_fill(bx, by, bw, 10, dark ? 0x1A1A1A : 0xE4E4E8);
    int fw = bw * percent / 100;
    if (fw > 0) d_fill(bx, by, fw, 10, c.accent);

    {
        char pct[8];
        snprintf(pct, sizeof(pct), "%d%%", percent);
        int tw = d_text_w(pct, 1);
        d_fill(bx, by + 12, bw, 14, c.card);     /* 擦掉上一帧的百分数 */
        d_text(bx + (bw - tw) / 2, by + 14, pct, 1, c.sub, c.card);
    }
    WJZKernel_cursor_show();
}

/* ── 底部短提示 ─────────────────────────────────────────────── */

void WJZKernel_toast(const char *text, int hold_ms, int dark) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) {
        WJZKernel_console_printf("  %s\n", text);
        return;
    }

    DPal c = d_pal(dark);
    int tw = d_text_w(text, 1);
    int w = tw + 56;
    int h = 44;
    int x = ((int)fb->width - w) / 2;
    int y = (int)fb->height - 96;

    WJZKernel_cursor_hide();
    d_fill(x + 5, y + 5, w, h, c.shadow);
    d_fill(x, y, w, h, dark ? 0x3A3A3A : 0x303036);
    /* 四个角各削一小块, 没有抗锯齿, 这样看着像圆角 */
    d_fill(x, y, 4, 4, c.card);
    d_fill(x + w - 4, y, 4, 4, c.card);
    d_fill(x, y + h - 4, 4, 4, c.card);
    d_fill(x + w - 4, y + h - 4, 4, 4, c.card);
    d_text(x + 28, y + 14, text, 1, 0xFFFFFF, dark ? 0x3A3A3A : 0x303036);
    WJZKernel_cursor_show();

    if (hold_ms > 0) WJZKernel_timer_sleep_ms((uint64_t)hold_ms);
}
