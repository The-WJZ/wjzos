/*
 * browser.c — 浏览器 (标签栏 + 地址栏 + 网页内容)
 *
 * 现在是真的能取网页了:
 *   - 地址栏里输入 http://... 按回车, 用内核里的 HTTP 客户端取回页面
 *   - 极简 HTML 解析后就地排版 (标题/段落/列表/超长行自动折行)
 *   - 页面里的链接蓝色下划线, Tab 循环选中, 回车打开, 也可以直接用鼠标点
 *   - 相对链接按当前页面地址补全
 *   - 上下键滚动, PgUp/PgDn 翻页, Home/End 到顶/到底
 *   - 点左上角 "终端" 方块或按 Esc 回到终端, 回来时整屏还原
 *
 * 支持 http:// 和 https:// (内置 TLS 1.2); 页面按 UTF-8 处理。
 */

#include "WJZKernel.h"
#include "fb.h"
#include "font.h"
#include "cursor.h"
#include "net.h"
#include "html.h"
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

/* ── 配色 ───────────────────────────────────────────────────── */

#define C_BAR        0x22222AU
#define C_BTN        0x33333DU
#define C_BTN_HOVER  0x45454FU
#define C_BTN_EDGE   0x5A5A66U
#define C_TAB        0x3A3A46U
#define C_ADDR       0x25252BU
#define C_ADDR_BOX   0x101015U
#define C_ADDR_TEXT  0xE6E6EEU
#define C_PAGE       0xFFFFFFU
#define C_TEXT       0x1A1A1AU
#define C_H1         0x111118U
#define C_H2         0x1F3A66U
#define C_ITEM       0x1A1A1AU
#define C_DIM        0x8A8A94U
#define C_ACCENT     0x1F6FEBU
#define C_ERR        0xB42318U
#define C_LINK       0x1449C8U
#define C_FOCUS_BG   0xFFF0B8U
#define C_SCROLL     0x8C93A6U
#define C_SCROLL_TRK 0xE6E7EEU

#define TOP_H   48
#define BTN_X   8
#define BTN_Y   8
#define BTN_W   76
#define BTN_H   32
#define TAB_X   92
#define TAB_Y   8
#define TAB_W   360
#define TAB_H   32
#define ADDR_Y  48
#define ADDR_H  40
#define PAGE_Y  (ADDR_Y + ADDR_H)
#define HINT_H  22

#define MARGIN      72
#define LINE_H      18
#define H1_LINE_H   38
#define BLOCK_GAP   10

#define SAVE_MAX (1024 * 4 * 768)
static uint8_t *g_screen_save;          /* 进浏览器时 malloc, 退出时 free */
static uint32_t g_save_bytes = 0;

static char     g_url[256];
static int      g_url_len;
static int      g_url_is_start;
static char     g_page_url[256];
static char     g_title[128];

static WJZKernel_html_block_t g_blocks[512];
static int      g_nblocks;
static char     g_arena[192 * 1024];
static char     g_raw[384 * 1024];
static int      g_scroll;
static int      g_total_h;
static char     g_status[96];

#define MAX_LINKS 96
static WJZKernel_html_link_t g_links[MAX_LINKS];
static int      g_nlinks;
static char     g_hrefbuf[8192];
static int      g_focus = -1;

#define MAX_RECTS 384
static int      g_nrects;
static int      g_rect_link[MAX_RECTS];
static int      g_rect_x0[MAX_RECTS];
static int      g_rect_x1[MAX_RECTS];
static int      g_rect_y[MAX_RECTS];

/* ── UTF-8 与文字 ───────────────────────────────────────────── */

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

/* 一个码点占几像素 (scale=1 时 ASCII 8, 汉字 16) */
static int cp_width(uint32_t cp, int scale) {
    return (cp < 0x80 ? 8 : 16) * scale;
}

static void blit_cp(int x, int y, uint32_t cp, int scale,
                    uint32_t fg, uint32_t bg) {
    const uint8_t *g;
    int gw;
    if (cp < 0x80) { g = WJZKernel_font_ascii((uint8_t)cp); gw = 8; }
    else           { g = WJZKernel_font_cjk(cp);            gw = 16; }
    if (!g) { g = WJZKernel_font_ascii('?'); gw = 8; if (!g) return; }

    for (int gy = 0; gy < 16; gy++) {
        for (int gx = 0; gx < gw; gx++) {
            int on = (g[gy * ((gw + 7) / 8) + (gx >> 3)] >> (7 - (gx & 7))) & 1;
            for (int sy = 0; sy < scale; sy++)
                for (int sx = 0; sx < scale; sx++)
                    WJZKernel_fb_putpixel((uint32_t)(x + gx * scale + sx),
                                          (uint32_t)(y + gy * scale + sy),
                                          on ? fg : bg);
        }
    }
}

static void draw_text(int x, int y, const char *s, int len, int scale,
                      uint32_t fg, uint32_t bg) {
    const unsigned char *p = (const unsigned char *)s;
    int i = 0;
    while (i < len && *p) {
        uint32_t cp;
        int n = utf8_next(p, &cp);
        blit_cp(x, y, cp, scale, fg, bg);
        x += cp_width(cp, scale);
        p += n;
        i += n;
    }
}

static int text_width(const char *s, int len, int scale) {
    const unsigned char *p = (const unsigned char *)s;
    int i = 0, w = 0;
    while (i < len && *p) {
        uint32_t cp;
        int n = utf8_next(p, &cp);
        w += cp_width(cp, scale);
        p += n;
        i += n;
    }
    return w;
}

static int text_width_utf8(const char *s) {
    return text_width(s, (int)strlen(s), 1);
}

/* ── 链接 ───────────────────────────────────────────────────── */

/* 块 block 内第 off 个字节属于哪个链接, -1 = 普通文字 */
static int link_at(int block, int off) {
    for (int i = 0; i < g_nlinks; i++) {
        if (g_links[i].block != block) continue;
        if (off >= g_links[i].start && off < g_links[i].end) return i;
    }
    return -1;
}

static int link_clickable(int i) {
    return i >= 0 && i < g_nlinks && g_hrefbuf[g_links[i].href] != 0;
}

static const char *link_href(int i) {
    return link_clickable(i) ? g_hrefbuf + g_links[i].href : "";
}

static void rect_add(int link, int x0, int x1, int abs_y) {
    if (g_nrects >= MAX_RECTS) return;
    g_rect_link[g_nrects] = link;
    g_rect_x0[g_nrects] = x0;
    g_rect_x1[g_nrects] = x1;
    g_rect_y[g_nrects] = abs_y;
    g_nrects++;
}

/* 画一段文字, 其中落在链接里的部分用蓝色/下划线 (焦点链接带底色) */
static void draw_runs(int block, int pos, int len, int x, int y, int abs_y,
                      int scale, uint32_t fg) {
    int i = 0;
    while (i < len) {
        int id = link_at(block, pos + i);
        int j = i + 1;
        while (j < len && link_at(block, pos + j) == id) j++;

        uint32_t color = (id >= 0) ? C_LINK : fg;
        uint32_t bg = (id >= 0 && id == g_focus) ? C_FOCUS_BG : C_PAGE;
        int seg_w = text_width(g_blocks[block].text + pos + i, j - i, scale);
        draw_text(x, y, g_blocks[block].text + pos + i, j - i, scale, color, bg);
        if (id >= 0) {
            WJZKernel_fb_fill((uint32_t)x, (uint32_t)(y + 16 * scale),
                              (uint32_t)seg_w, 1, color);
            rect_add(id, x, x + seg_w, abs_y);
        }
        x += seg_w;
        i = j;
    }
}

/* ── 界面 ───────────────────────────────────────────────────── */

static void draw_terminal_button(int hover) {
    WJZKernel_fb_fill(BTN_X, BTN_Y, BTN_W, BTN_H, hover ? C_BTN_HOVER : C_BTN);
    WJZKernel_fb_fill(BTN_X, BTN_Y, BTN_W, 1, C_BTN_EDGE);
    WJZKernel_fb_fill(BTN_X, BTN_Y + BTN_H - 1, BTN_W, 1, C_BTN_EDGE);
    WJZKernel_fb_fill(BTN_X, BTN_Y, 1, BTN_H, C_BTN_EDGE);
    WJZKernel_fb_fill(BTN_X + BTN_W - 1, BTN_Y, 1, BTN_H, C_BTN_EDGE);

    const char *t = "终端";
    int tw = text_width_utf8(t);
    int tx = BTN_X + (BTN_W - tw) / 2;
    int ty = BTN_Y + (BTN_H - 16) / 2;
    const unsigned char *p = (const unsigned char *)t;
    while (*p) {
        uint32_t cp;
        int n = utf8_next(p, &cp);
        blit_cp(tx, ty, cp, 1, 0xFFFFFF, hover ? C_BTN_HOVER : C_BTN);
        tx += cp_width(cp, 1);
        p += n;
    }
}

static void draw_tab(void) {
    WJZKernel_fb_fill(TAB_X, TAB_Y, TAB_W, TAB_H, C_TAB);
    WJZKernel_fb_fill(TAB_X, TAB_Y + TAB_H - 2, TAB_W, 2, C_ACCENT);

    const char *title = g_title[0] ? g_title : "新标签页";
    /* 太长就截断 */
    char buf[40];
    int maxw = TAB_W - 24;
    int i = 0, w = 0;
    const unsigned char *p = (const unsigned char *)title;
    while (*p) {
        uint32_t cp;
        int n = utf8_next(p, &cp);
        int cw = cp_width(cp, 1);
        if (w + cw > maxw) {
            /* 末尾加省略号 */
            memcpy(buf + i, "...", 3);
            i += 3;
            break;
        }
        if (i + n > (int)sizeof(buf) - 4) break;
        memcpy(buf + i, p, (size_t)n);
        i += n;
        w += cw;
        p += n;
    }
    buf[i] = 0;
    draw_text(TAB_X + 12, TAB_Y + (TAB_H - 16) / 2, buf, i, 1, 0xE6E6EE, C_TAB);
}

static void draw_addr(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb) return;

    WJZKernel_fb_fill(0, ADDR_Y, fb->width, ADDR_H, C_ADDR);
    int box_x = 96, box_w = (int)fb->width - 96 - 220;
    WJZKernel_fb_fill(box_x, ADDR_Y + 8, box_w, 24, C_ADDR_BOX);

    /* 网址太长时显示尾部 */
    const char *u = g_url;
    int len = g_url_len;
    int maxw = box_w - 20;
    while (text_width(u, len, 1) > maxw && len > 0) { u++; len--; }
    draw_text(box_x + 10, ADDR_Y + 12, u, len, 1, C_ADDR_TEXT, C_ADDR_BOX);

    if (g_status[0])
        draw_text(box_x + box_w + 12, ADDR_Y + 12, g_status,
                  (int)strlen(g_status), 1, C_DIM, C_ADDR);
}

static uint32_t style_color(int style) {
    switch (style) {
    case WJZKERNEL_HTML_STYLE_H1:   return C_H1;
    case WJZKERNEL_HTML_STYLE_H2:   return C_H2;
    case WJZKERNEL_HTML_STYLE_ITEM: return C_ITEM;
    case WJZKERNEL_HTML_STYLE_CODE: return 0x2A2A2AU;
    default:                        return C_TEXT;
    }
}

/* 找一行能放下多少 (返回终点在块内的字节下标), 同时算出宽度 */
static int line_fit(const char *s, int len, int maxw, int scale, int *w_out) {
    int i = 0, w = 0, last_space = -1;
    while (i < len) {
        uint32_t cp;
        int n = utf8_next((const unsigned char *)s + i, &cp);
        int cw = cp_width(cp, scale);
        if (cp == ' ') last_space = i;
        if (w + cw > maxw && i > 0) {
            if (last_space > 0) {
                *w_out = text_width(s, last_space, scale);
                return last_space;
            }
            *w_out = w;
            return i;
        }
        w += cw;
        i += n;
    }
    *w_out = w;
    return len;
}

/* 排版 + 绘制。draw=0 只算高度。返回结束时的 y。 */
static int layout_page(int draw, int clip_top, int clip_bottom) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    int page_w = fb ? (int)fb->width : 1024;
    int y = PAGE_Y + 10;
    int maxw = page_w - MARGIN * 2;

    if (draw) g_nrects = 0;

    for (int b = 0; b < g_nblocks; b++) {
        WJZKernel_html_block_t *blk = &g_blocks[b];
        int scale = (blk->style == WJZKERNEL_HTML_STYLE_H1) ? 2 : 1;
        int line_h = (scale == 2) ? H1_LINE_H : LINE_H;
        int indent = (blk->style == WJZKERNEL_HTML_STYLE_ITEM) ? 16 : 0;
        uint32_t fg = style_color(blk->style);

        int pos = 0;
        int first = 1;
        while (pos < blk->len) {
            int w = 0;
            int end = line_fit(blk->text + pos, blk->len - pos, maxw - indent, scale, &w);
            if (end <= pos) end = blk->len;

            int lx = MARGIN + indent;
            int ly = y - g_scroll;

            if (draw && ly >= clip_top && ly < clip_bottom) {
                if (first && indent) {
                    draw_text(MARGIN, ly, "- ", 2, 1, fg, C_PAGE);
                }
                draw_runs(b, pos, end - pos, lx, ly, y, scale, fg);
            }

            y += line_h;
            pos += end;
            while (pos < blk->len && blk->text[pos] == ' ') pos++;
            first = 0;
        }

        y += BLOCK_GAP;
    }
    return y;
}

static void draw_scrollbar(int total, int view_h) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || total <= view_h) return;

    int track_y = PAGE_Y + 8;
    int track_h = (int)fb->height - track_y - 8;
    int bar_h = track_h * view_h / total;
    if (bar_h < 24) bar_h = 24;
    if (bar_h > track_h) bar_h = track_h;
    int max_scroll = total - view_h;
    int bar_y = track_y + (track_h - bar_h) * g_scroll / (max_scroll > 0 ? max_scroll : 1);

    WJZKernel_fb_fill((uint32_t)(fb->width - 10), (uint32_t)track_y, 4,
                      (uint32_t)track_h, C_SCROLL_TRK);
    WJZKernel_fb_fill((uint32_t)(fb->width - 10), (uint32_t)bar_y, 4,
                      (uint32_t)bar_h, C_SCROLL);
}

static void redraw(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb) return;

    WJZKernel_cursor_hide();
    WJZKernel_fb_fill(0, 0, fb->width, TOP_H, C_BAR);
    /* 右上角关闭按钮: 没有鼠标键盘的机器上, 这是唯一的出口 */
    draw_text((int)fb->width - 34, 14, "\xC3\x97", 2, 2, C_DIM, C_BAR);

    draw_terminal_button(0);
    draw_tab();
    draw_addr();

    WJZKernel_fb_fill(0, PAGE_Y, fb->width, fb->height - PAGE_Y, C_PAGE);

    int view_h = (int)fb->height - PAGE_Y - 16 - HINT_H;
    g_total_h = layout_page(0, 0, 0) - (PAGE_Y + 10);
    if (g_scroll > g_total_h - view_h) g_scroll = g_total_h - view_h;
    if (g_scroll < 0) g_scroll = 0;

    layout_page(1, PAGE_Y, (int)fb->height - HINT_H);
    draw_scrollbar(g_total_h, view_h);

    /* 底部提示栏: 这台机器没有键盘提示就永远出不去, 写死一行 */
    int hy = (int)fb->height - HINT_H;
    WJZKernel_fb_fill(0, (uint32_t)hy, fb->width, HINT_H, C_BAR);
    {
        const char *hint =
            "Esc 退出 · Tab 选链接 · Enter 打开 · ↑↓/PgUp/PgDn 滚动 · 点 × 关闭";
        draw_text(MARGIN / 2, hy + 4, hint, (int)strlen(hint), 1, C_DIM, C_BAR);
    }
    WJZKernel_cursor_show();
}

/* ── 整屏备份 / 恢复 ─────────────────────────────────────────── */

static void screen_save(void) {
    if (!g_screen_save) g_screen_save = (uint8_t *)malloc(WJZKernel_snap_cap());
    if (!g_screen_save) { g_save_bytes = 0; return; }
    int n = WJZKernel_snap_encode(g_screen_save, WJZKernel_snap_cap(), 0);
    g_save_bytes = (n > 0) ? (uint32_t)n : 0;
}

static void screen_restore(void) {
    if (g_screen_save && g_save_bytes)
        WJZKernel_snap_decode(g_screen_save, g_save_bytes, 0);
    if (g_screen_save) free(g_screen_save);
    g_screen_save = NULL;
    g_save_bytes = 0;
}

static int in_terminal_button(int mx, int my) {
    return mx >= BTN_X && mx < BTN_X + BTN_W &&
           my >= BTN_Y && my < BTN_Y + BTN_H;
}

/* 右上角关闭按钮的区域 (画的时候在 width-34 起, 32px 见方) */
static int in_close_button(int mx, int my) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    int right = fb ? (int)fb->width : 1024;
    return mx >= right - 40 && mx < right - 4 && my >= 6 && my < 46;
}

/* ── 地址解析 ───────────────────────────────────────────────── */

static int has_scheme(const char *u) {
    for (int i = 0; u[i]; i++) {
        if (u[i] == ':') return u[i + 1] == '/';
        if (!((u[i] >= 'a' && u[i] <= 'z') || (u[i] >= 'A' && u[i] <= 'Z') ||
              (u[i] >= '0' && u[i] <= '9') || u[i] == '+' || u[i] == '-' ||
              u[i] == '.'))
            return 0;
    }
    return 0;
}

/* 把 href 按 base 补成绝对地址; 空串或 javascript:/mailto:/# 返回 0 */
static int resolve_url(const char *base, const char *href, char *out, int max) {
    if (!href || !href[0]) return 0;
    if (href[0] == '#') return 0;
    if (strncmp(href, "javascript:", 11) == 0) return 0;
    if (strncmp(href, "mailto:", 7) == 0) return 0;
    if (strncmp(href, "data:", 5) == 0) return 0;

    if (has_scheme(href)) {
        snprintf(out, (size_t)max, "%s", href);
        return 1;
    }

    const char *p = strstr(base, "://");
    if (!p) return 0;
    int scheme_len = (int)(p - base) + 1;          /* "http:" */
    const char *host = p + 3;
    int host_len = 0;
    while (host[host_len] && host[host_len] != '/' && host[host_len] != '?' &&
           host[host_len] != '#')
        host_len++;

    if (href[0] == '/' && href[1] == '/') {
        snprintf(out, (size_t)max, "%.*s%s", scheme_len, base, href);
        return 1;
    }
    if (href[0] == '/') {
        snprintf(out, (size_t)max, "%.*s%s", (int)(host - base) + host_len, base, href);
        return 1;
    }

    /* 相对路径: base 截到最后一个 '/' (没有路径就补一个 '/') */
    int cut = (int)strlen(base);
    while (cut > (int)(host - base) + host_len && base[cut - 1] != '/') cut--;
    if (cut > 0 && base[cut - 1] != '/') {
        cut = (int)(host - base) + host_len;
    }
    if (cut > 0 && base[cut - 1] != '/') {
        snprintf(out, (size_t)max, "%.*s/%s", cut, base, href);
        return 1;
    }
    snprintf(out, (size_t)max, "%.*s%s", cut, base, href);
    return 1;
}

/* ── 起始页 / 导航 ──────────────────────────────────────────── */

static const char START_HTML[] =
    "<h1>WJZOS 浏览器</h1>"
    "<p>在地址栏里输入网址, 按回车打开。支持 http:// 和 https://。</p>"
    "<p>页面里的链接是蓝色下划线, 按 Tab 选中, 回车打开, 也可以直接用鼠标点。</p>"
    "<p>可以试试: <a href=\"https://example.com/\">example.com</a> 或 "
    "<a href=\"http://10.0.2.2:8000/long.html\">本机测试页</a>。</p>"
    "<p>上下方向键滚动页面, PgUp / PgDn 翻页, Home / End 到顶 / 到底。"
    "点左上角 “终端” 或按 Esc 回到终端。</p>"
    "<p>当前版本: 极简 HTML 排版 — 标题、段落、列表、图片占位、实体解码。"
    "没有 CSS / JavaScript / 图片解码。</p>";

static void parse_page(const char *html, int len) {
    g_title[0] = 0;
    g_focus = -1;
    g_nrects = 0;
    g_nblocks = WJZKernel_html_parse(html, len, g_title, (int)sizeof(g_title),
                                     g_blocks, 512, g_arena, (int)sizeof(g_arena),
                                     g_links, MAX_LINKS, &g_nlinks,
                                     g_hrefbuf, (int)sizeof(g_hrefbuf));
    g_scroll = 0;
}

static void set_start_page(void) {
    strcpy(g_url, "wjz://start");
    g_url_len = (int)strlen(g_url);
    strcpy(g_page_url, g_url);
    g_url_is_start = 1;
    g_status[0] = 0;
    parse_page(START_HTML, (int)strlen(START_HTML));
    if (g_title[0] == 0) strcpy(g_title, "起始页");
}

static void show_error(const char *msg) {
    g_nblocks = 0;
    g_nlinks = 0;
    g_focus = -1;
    g_title[0] = 0;
    strcpy(g_title, "打不开");
    snprintf(g_status, sizeof(g_status), "%s", msg);

    /* 错误信息也塞成一个块, 走同一套排版 */
    int n = (int)strlen(msg);
    if (n > (int)sizeof(g_arena) - 1) n = (int)sizeof(g_arena) - 1;
    memcpy(g_arena, msg, (size_t)n);
    g_arena[n] = 0;
    g_blocks[0].style = WJZKERNEL_HTML_STYLE_BODY;
    g_blocks[0].len = (uint16_t)n;
    g_blocks[0].text = g_arena;
    g_nblocks = 1;
    g_scroll = 0;
}

static void navigate(const char *target_in) {
    if (!target_in || !target_in[0]) return;

    char target[256];
    snprintf(target, sizeof(target), "%s", target_in);

    /* 去掉 #锚点, HTTP 请求不需要它 */
    char *hash = strchr(target, '#');
    if (hash) *hash = 0;
    if (!target[0]) return;

    /* 没写协议头就按 http:// 处理, 省得手打 "http://" */
    if (!has_scheme(target) && strncmp(target, "//", 2) != 0) {
        char tmp[256];
        snprintf(tmp, sizeof(tmp), "http://%s",
                 strncmp(target, "//", 2) == 0 ? target + 2 : target);
        snprintf(target, sizeof(target), "%s", tmp);
    }

    snprintf(g_url, sizeof(g_url), "%s", target);
    g_url_len = (int)strlen(g_url);
    g_url_is_start = 0;
    strcpy(g_page_url, g_url);

    if (strncmp(target, "wjz://", 6) == 0) {
        set_start_page();
        redraw();
        return;
    }

    strcpy(g_status, "正在加载...");
    g_title[0] = 0;
    g_focus = -1;
    redraw();

    if (strncmp(target, "http://", 7) != 0 && strncmp(target, "https://", 8) != 0) {
        show_error("只支持 http:// 和 https:// 开头的网址");
        redraw();
        return;
    }

    int len = 0;
    char err[96];
    err[0] = 0;

    int rc = WJZKernel_http_get(target, g_raw, (int)sizeof(g_raw), &len,
                                err, (int)sizeof(err));
    if (rc != 0) {
        show_error(err[0] ? err : "打开失败");
        redraw();
        return;
    }

    parse_page(g_raw, len);
    if (g_nblocks <= 0) {
        show_error("这个页面没有可显示的文本");
        redraw();
        return;
    }
    if (g_title[0] == 0) {
        const char *h = strstr(target, "://");
        snprintf(g_title, sizeof(g_title), "%s", h ? h + 3 : target);
    }
    snprintf(g_status, sizeof(g_status), "%d 字节", len);
    redraw();
}

static void open_link(int i) {
    if (!link_clickable(i)) return;
    char t[256];
    if (!resolve_url(g_page_url, link_href(i), t, (int)sizeof(t))) return;
    navigate(t);
}

/* ── 地址栏输入 ─────────────────────────────────────────────── */

static void url_clear(void) {
    g_url[0] = 0;
    g_url_len = 0;
    g_url_is_start = 0;
}

static void url_append(char c) {
    if (g_url_len < (int)sizeof(g_url) - 1) {
        g_url[g_url_len++] = c;
        g_url[g_url_len] = 0;
    }
}

static void url_backspace(void) {
    if (g_url_len > 0) {
        g_url_len--;
        g_url[g_url_len] = 0;
    }
}

/* Tab 选中下一个链接, 并保证它在屏幕上 */
static void focus_next_link(void) {
    int n = g_nlinks;
    if (n <= 0) return;
    for (int k = 1; k <= n; k++) {
        int i = (g_focus + k) % n;
        if (!link_clickable(i)) continue;
        g_focus = i;

        WJZKernel_FB *fb = WJZKernel_fb_get();
        int top = PAGE_Y + 8, bottom = fb ? (int)fb->height - 16 : 702;
        int first = -1, last = -1;
        for (int r = 0; r < g_nrects; r++) {
            if (g_rect_link[r] != i) continue;
            if (first < 0 || g_rect_y[r] < first) first = g_rect_y[r];
            if (last < 0 || g_rect_y[r] > last) last = g_rect_y[r];
        }
        if (first >= 0) {
            int sy0 = first - g_scroll;
            int sy1 = last + LINE_H - g_scroll;
            if (sy0 < top) g_scroll = first - top;
            else if (sy1 > bottom) g_scroll = last + LINE_H - bottom;
            int view_h = bottom - PAGE_Y + 8;
            int maxs = g_total_h - view_h;
            if (maxs < 0) maxs = 0;
            if (g_scroll < 0) g_scroll = 0;
            if (g_scroll > maxs) g_scroll = maxs;
        }
        snprintf(g_status, sizeof(g_status), "%s", link_href(i));
        redraw();
        return;
    }
}

/* ── 主循环 ─────────────────────────────────────────────────── */

void WJZKernel_browser_run(const char *url) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) {
        WJZKernel_console_puts("浏览器需要图形模式 (当前是 VGA 文本)。\n");
        return;
    }
    if ((uint64_t)fb->pitch * fb->height > SAVE_MAX) {
        WJZKernel_console_puts("分辨率过大, 浏览器暂不支持。\n");
        return;
    }

    set_start_page();

    WJZKernel_console_caret(0);      /* 整屏归浏览器, 终端光标先收起来 */
    WJZKernel_cursor_hide();
    screen_save();
    redraw();
    WJZKernel_cursor_show();

    if (url && url[0]) navigate(url);

    int hover = 0;
    int pressed = 0;
    int prev_buttons = 0;
    int view_h = (int)fb->height - PAGE_Y - 16;

    for (;;) {
        WJZKernel_input_event_t ev;
        WJZKernel_input_read(&ev);

        if (ev.type == WJZKERNEL_EVENT_MOUSE) {
            if (ev.mouse.abs) WJZKernel_cursor_set(ev.mouse.abs_x, ev.mouse.abs_y);
            else               WJZKernel_cursor_move(ev.mouse.dx, ev.mouse.dy);

            int32_t cx = 0, cy = 0;
            WJZKernel_cursor_position(&cx, &cy);
            int over = in_terminal_button(cx, cy);
            if (over != hover) {
                hover = over;
                WJZKernel_cursor_hide();
                draw_terminal_button(hover);
                WJZKernel_cursor_show();
            }

            uint32_t buttons = ev.mouse.buttons;
            if (ev.mouse.wheel != 0) {
                int w = ev.mouse.wheel;
                if (w > 5) w = 5;
                if (w < -5) w = -5;
                int step = LINE_H * 3;
                g_scroll -= w * step;
                if (g_scroll < 0) g_scroll = 0;
                int maxs = g_total_h - view_h;
                if (maxs < 0) maxs = 0;
                if (g_scroll > maxs) g_scroll = maxs;
                redraw();
                prev_buttons = (int)buttons;
                continue;
            }
            if (!prev_buttons && (buttons & 1)) {
                if (in_close_button(cx, cy)) {
                    prev_buttons = (int)buttons;
                    goto done;
                }
                pressed = over;
                if (!over) {
                    /* 点在链接上就直接打开 */
                    int hit = -1;
                    for (int r = 0; r < g_nrects && hit < 0; r++) {
                        int sy = g_rect_y[r] - g_scroll;
                        if (cy >= sy && cy < sy + LINE_H &&
                            cx >= g_rect_x0[r] && cx < g_rect_x1[r])
                            hit = g_rect_link[r];
                    }
                    if (hit >= 0 && link_clickable(hit)) {
                        prev_buttons = (int)buttons;
                        WJZKernel_cursor_hide();
                        open_link(hit);
                        WJZKernel_cursor_show();
                        continue;
                    }
                }
            }
            if (prev_buttons && !(buttons & 1)) {
                if (pressed && over) {
                    prev_buttons = (int)buttons;
                    goto done;
                }
                pressed = 0;
            }
            prev_buttons = (int)buttons;
        } else if (ev.type == WJZKERNEL_EVENT_KEY) {
            if (!ev.key.pressed) continue;
            unsigned char ch = (unsigned char)ev.key.ch;

            if (ch == 27 || ch == 3) break;          /* Esc / Ctrl-C */

            if (ch == '\t') {
                focus_next_link();
            } else if (ch == '\n' || ch == '\r') {
                if (link_clickable(g_focus)) open_link(g_focus);
                else navigate(g_url);
            } else if (ch == '\b' || ch == 127) {
                g_focus = -1;
                g_status[0] = 0;
                url_backspace();
                g_url_is_start = 0;
                redraw();
            } else if (ch == WJZKERNEL_KEY_UP || ch == WJZKERNEL_KEY_DOWN ||
                       ch == WJZKERNEL_KEY_PGUP || ch == WJZKERNEL_KEY_PGDN ||
                       ch == WJZKERNEL_KEY_HOME || ch == WJZKERNEL_KEY_END) {
                int step = LINE_H * 3;
                if (ch == WJZKERNEL_KEY_PGUP || ch == WJZKERNEL_KEY_PGDN)
                    step = view_h - 20;
                if (ch == WJZKERNEL_KEY_HOME) { g_scroll = 0; redraw(); continue; }
                if (ch == WJZKERNEL_KEY_END) {
                    g_scroll = g_total_h;
                    redraw();
                    continue;
                }
                if (ch == WJZKERNEL_KEY_UP || ch == WJZKERNEL_KEY_PGUP)
                    g_scroll -= step;
                else
                    g_scroll += step;
                if (g_scroll < 0) g_scroll = 0;
                int maxs = g_total_h - view_h;
                if (maxs < 0) maxs = 0;
                if (g_scroll > maxs) g_scroll = maxs;
                redraw();
            } else if (ch >= 0x20 && ch < 0x7F) {
                if (g_url_is_start) {
                    g_url_is_start = 0;
                    url_clear();
                }
                g_focus = -1;
                g_status[0] = 0;
                url_append((char)ch);
                redraw();
            }
        }
    }

done:
    WJZKernel_cursor_hide();
    int restored = (g_save_bytes != 0);
    screen_restore();
    if (!restored) {
        WJZKernel_console_clear();
        WJZKernel_console_puts("  浏览器已关闭 (未能还原之前的画面)\n\n");
        WJZKernel_shell_prompt();
    }
    WJZKernel_cursor_show();
    WJZKernel_console_caret(1);
}
