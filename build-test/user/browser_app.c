/* browser_app.c —— WJZOS 内置浏览器 v3（独立用户态 ring-3 进程，槽位 5）
 *
 * v3 相对 v2 的能力：
 *   - HTTP 状态码透传到用户态（内核 syscall 33）：200/204/3xx/404/500… 与
 *     网络错误（DNS/连接/TLS 握手失败）在状态栏和页面顶部分开显示。
 *   - 跳转链路：内核自动跟随 3xx，浏览器同时展示原始跳转码与最终状态。
 *   - 基础 HTML 语义：h1-h6 换行、ul/li 列表符号、br/hr、粗体/斜体标签保留文本；
 *     <style>/<script>/<head> 内容不进正文；内联 style="display:none" 隐藏元素；
 *     <img src alt> 给出文本占位 [图片: alt]（不做真实位图解码）。
 *   - 既有 v2 能力：URL 输入补全、历史后退/前进、刷新、主页、滚动、链接点击跳转。
 *
 * v4 增补（2026-12-29）：
 *   - 基础 CSS：<style> 规则与内联 style 的 color / font-weight / font-size(px) /
 *     text-align:center，选择器支持 tag、.class、tag.class、body、*；
 *   - 排版：h1/h2 大号粗体、h3-h6/strong 加粗、hr 画分隔线、code/pre 等宽色块、
 *     居中行按宽度居中、状态栏文字截断避免与右侧提示重叠；
 *   - 图片：<img src alt> 输出独立占位框，抓取 PNG IHDR 显示真实宽高（不解码像素）；
 *     仍无 JS、无完整 CSS 级联/盒模型/浮动布局、无表单提交。
 *
 * 明确不做：无 JS、无完整 CSS 级联/盒模型/布局、无图片像素解码、无表单提交。
 * 所有绘制通过显示列表交给内核合成服务，应用进程不直接访问 framebuffer。
 */
#include "wjz_gui_client.h"
#include <stdint.h>

extern int snprintf(char *buf, unsigned long n, const char *fmt, ...);
extern int strlen(const char *s);
extern int strcmp(const char *a, const char *b);
extern int strncmp(const char *a, const char *b, unsigned long n);
extern char *strcpy(char *d, const char *s);
extern char *strncpy(char *d, const char *s, unsigned long n);
extern char *strstr(const char *h, const char *n);
extern char *strchr(const char *s, int c);
extern void *memcpy(void *d, const void *s, unsigned long n);
extern void *memset(void *d, int c, unsigned long n);
extern int wjz_net_ready(void);

#define W 1024
#define H 768
#define TOP 46
#define ADDR_Y 8
#define ADDR_H 30
#define PAGE_Y (TOP + 10)
#define BANNER_Y (PAGE_Y + 8)
#define BODY_Y (PAGE_Y + 36)
#define LINE_H 24
#define MAX_VISIBLE 26
#define MAX_URL 192
#define RAW_CAP 262144
#define TXT_CAP 16384
#define MAX_LINES 512
#define MAX_LINKS 20
#define HIST_CAP 64

/* ?????0x1F ????????? id ????0x1E ?????
 * 0x1D ????????? id ????0x1C ??????????? */
#define MK_LINK_START 0x1F
#define MK_LINK_END   0x1E
#define MK_IMG        0x1D
#define MK_HR         0x1C

/* ?? CSS / ?????????????? g_txt ??? */
#define STY_BOLD   1
#define STY_BIG    2
#define STY_CENTER 4
#define STY_CODE   8
static unsigned char g_tsty[TXT_CAP];
static unsigned int  g_tcol[TXT_CAP];
static unsigned int  g_tbg[TXT_CAP];
static unsigned int  g_tbrd[TXT_CAP];
static unsigned char g_tpad[TXT_CAP];
static unsigned char g_cur_sty;
static unsigned int  g_cur_col, g_cur_bg, g_cur_brd;
static unsigned char g_cur_pad;
#define STY_ITAL 16
#define STY_UND  32

static char g_url[MAX_URL];          /* 地址栏当前内容 */
static int g_url_len;
static int g_editing = 1;
static int g_clear_on_type = 1;

static char g_raw[RAW_CAP];
static char g_txt[TXT_CAP];
static int g_txt_len;
static int g_scroll;
static int g_loading;
static int g_http_fail;               /* 网络/协议层失败（rc!=0 或无内容） */
static int g_home;                    /* 内置主页（不联网） */
static int g_dirty = 1;
static char g_status_msg[160];
static void draw(void);

/* 最近一次 HTTP 请求的结果 */
static int  g_status;                 /* 最终状态码（0 = 无响应） */
static int  g_redirect;               /* 链路里的 3xx 跳转码（0 = 无跳转） */
static char g_fail[96];               /* 内核带回的失败原因 */
static char g_status_label[96];       /* 页面顶部横幅文字 */
static int  g_is_tls;                 /* 本次 URL 是否 https:// */
static int  g_page_tls_ver;           /* 主文档请求实际协商的 TLS 版本（不受后续子资源影响） */

static char g_cur_url[MAX_URL];      /* 当前页面 URL */
static char g_hist[HIST_CAP][MAX_URL];
static int g_hist_len;
static int g_hist_cur = -1;

typedef struct { int off; int len; } Line;
static Line g_lines[MAX_LINES];
static int g_nlines;
static int g_line_link[MAX_LINES];   /* 该行命中的链接 id，-1 = 无 */
static int g_line_lx0[MAX_LINES];
static int g_line_lx1[MAX_LINES];
static int g_line_img[MAX_LINES];    /* >=0: ???????????? id */
static int g_line_hr[MAX_LINES];     /* 1: ???????? */
static unsigned char g_line_sty[MAX_LINES]; /* ???????? */
static unsigned int g_line_col[MAX_LINES];  /* ??????0=?? */
static unsigned int  g_line_bg[MAX_LINES];
static unsigned int  g_line_brd[MAX_LINES];
static unsigned char g_line_pad[MAX_LINES];

/* ?????v4: ?? src/alt?????? PNG IHDR ?????? */
typedef struct { char src[128]; char alt[48]; int w; int h; } ImgRef;
#define IMGW 32
#define IMGH 16
static ImgRef g_img[8];
static int g_nimg;
static char g_imgtmp[20000];
static unsigned char g_imgpx[8][IMGW * IMGH * 3];
static unsigned char g_haspx[8];

static char g_link_href[MAX_LINKS][128];
static int g_nlinks;

/* 主页内置链接（兜底测试入口，不依赖命令行输入 URL） */
static char g_home_link_href[128];
static int g_home_link[4];   /* x,y,w,h */

/* ── 小工具 ──────────────────────────────────────────────── */
static void add_txt(char c) {
    if (g_txt_len < TXT_CAP - 1) {
        g_tsty[g_txt_len] = g_cur_sty;
        g_tcol[g_txt_len] = g_cur_col;
        g_tbg[g_txt_len] = g_cur_bg;
        g_tbrd[g_txt_len] = g_cur_brd;
        g_tpad[g_txt_len] = g_cur_pad;
        g_txt[g_txt_len++] = c;
    }
}
static void add_str(const char *s) { while (s && *s) add_txt(*s++); }

static int ci_equal_n(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
    }
    return 1;
}

static int is_block_tag(const char *tag, int n) {
    static const char *blocks[] = { "p", "div", "br", "li", "tr", "h1", "h2", "h3",
        "h4", "h5", "h6", "section", "article", "header", "footer",
        "ul", "ol", "table", "hr", "title", 0 };
    for (int i = 0; blocks[i]; i++) {
        int l = strlen(blocks[i]);
        if (l == n && strncmp(tag, blocks[i], n) == 0) return 1;
    }
    return 0;
}

static void add_utf8_cp(unsigned int cp) {
    if (cp < 0x80) add_txt((char)cp);
    else if (cp < 0x800) { add_txt((char)(0xC0 | (cp >> 6))); add_txt((char)(0x80 | (cp & 0x3F))); }
    else if (cp < 0x10000) { add_txt((char)(0xE0 | (cp >> 12))); add_txt((char)(0x80 | ((cp >> 6) & 0x3F))); add_txt((char)(0x80 | (cp & 0x3F))); }
    else { add_txt((char)(0xF0 | (cp >> 18))); add_txt((char)(0x80 | ((cp >> 12) & 0x3F))); add_txt((char)(0x80 | ((cp >> 6) & 0x3F))); add_txt((char)(0x80 | (cp & 0x3F))); }
}
static void decode_entity(const char *s, int len, int *used) {
    *used = 0;
    if (len >= 3 && s[0] == '#') {
        unsigned int cp = 0; int k = 1, any = 0, hex = 0;
        if (k < len && (s[k] == 'x' || s[k] == 'X')) { hex = 1; k++; }
        for (; k < len && k < 12; k++) {
            char c = s[k];
            if (c == ';') break;
            int v = -1;
            if (c >= '0' && c <= '9') v = c - '0';
            else if (hex && c >= 'a' && c <= 'f') v = c - 'a' + 10;
            else if (hex && c >= 'A' && c <= 'F') v = c - 'A' + 10;
            if (v < 0) { any = 0; break; }
            cp = cp * (hex ? 16u : 10u) + (unsigned int)v; any = 1;
        }
        if (any && k < len && s[k] == ';' && cp <= 0x10FFFF && cp != 0) { add_utf8_cp(cp); *used = k + 1; return; }
    }
    if (len >= 4 && strncmp(s, "amp;", 4) == 0) { add_txt('&'); *used = 4; }
    else if (len >= 3 && strncmp(s, "lt;", 3) == 0) { add_txt('<'); *used = 3; }
    else if (len >= 3 && strncmp(s, "gt;", 3) == 0) { add_txt('>'); *used = 3; }
    else if (len >= 5 && strncmp(s, "quot;", 5) == 0) { add_txt('"'); *used = 5; }
    else if (len >= 5 && strncmp(s, "nbsp;", 5) == 0) { add_txt(' '); *used = 5; }
    else if (len >= 4 && strncmp(s, "#39;", 4) == 0) { add_txt('\''); *used = 4; }
}

/* 从标签属性里提取指定属性值：返回 1 并写入 buf */
static int extract_attr(const char *tag, int tag_len, const char *name,
                        char *buf, int cap) {
    buf[0] = 0;
    const char *p = tag;
    const char *end = tag + tag_len;
    int nl = strlen(name);
    while (p < end) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
        if (p + nl <= end && ci_equal_n(p, name, nl)) {
            const char *q = p + nl;
            while (q < end && (*q == ' ' || *q == '\t')) q++;
            if (q < end && *q == '=') {
                q++;
                while (q < end && (*q == ' ' || *q == '\t')) q++;
                char qt = 0;
                if (q < end && (*q == '"' || *q == '\'')) { qt = *q; q++; }
                int n = 0;
                while (q < end && n < cap - 1) {
                    if (qt && *q == qt) break;
                    if (!qt && (*q == ' ' || *q == '>' || *q == '\t')) break;
                    buf[n++] = *q++;
                }
                buf[n] = 0;
                return buf[0] != 0;
            }
        }
        p++;
    }
    return 0;
}

/* 兼容 v2 命名：href 提取 */
static int extract_href(const char *tag, int tag_len, char *href, int cap) {
    return extract_attr(tag, tag_len, "href", href, cap);
}

/* 内联 style 里是否声明 display:none */
static int style_hidden(const char *tag, int tag_len) {
    char style[160];
    if (!extract_attr(tag, tag_len, "style", style, sizeof(style))) return 0;
    const char *p = style;
    while (*p) {
        while (*p == ';' || *p == ' ' || *p == '\t') p++;
        const char *k = p;
        while (*p && *p != ':' && *p != ';') p++;
        int kn = (int)(p - k);
        while (*p == ':' || *p == ' ' || *p == '\t') p++;
        const char *v = p;
        while (*v && *v != ';') v++;
        if (kn == 7 && ci_equal_n(k, "display", 7)) {
            const char *q = p;
            while (q < v && (*q == ' ' || *q == '\t')) q++;
            if (v - q >= 4 && ci_equal_n(q, "none", 4)) return 1;
        }
        p = v;
    }
    return 0;
}

/* display:none 元素栈（同名标签成对弹出） */
static char g_hidden[8][12];
static int g_nhidden;

static void hidden_open(const char *tag, int tn) {
    if (g_nhidden >= 8) return;
    int k = 0;
    for (; k < tn && k < 11; k++) g_hidden[g_nhidden][k] = tag[k];
    g_hidden[g_nhidden][k] = 0;
    g_nhidden++;
}
static void hidden_close(const char *tag, int tn) {
    if (g_nhidden <= 0) return;
    char *top = g_hidden[g_nhidden - 1];
    if (strncmp(top, tag, tn) == 0) g_nhidden--;
}

/* ?? ?? CSS ?????/?/?? style??????????????????????
 * ??: color / font-weight / font-size(px) / text-align(center) / display:none
 * ???: tag?.class?tag.class?body?*??????/????? @??? */
typedef struct { unsigned int color, bgcol, brdcol; unsigned char has_col, has_bg, has_brd, bold, big, center, code, hidden, pad, mt, italic, underline; } Sty;
#define MAX_CSS 128
#define CSS_SEL_MAX 48
static char g_css_sel[MAX_CSS][CSS_SEL_MAX];
static Sty  g_css_sty[MAX_CSS];
static unsigned char g_css_spec[MAX_CSS];   /* 简化优先级: 1=标签/通配, 2=类/后代, 3=#id */
static int  g_ncss;
static char g_extcss[16384];       /* <link rel=stylesheet> 下载汇总（最多 6 张，支持较大样式表） */
static int  g_nlinkcss, g_extscript;

static Sty g_stk[16];
static char g_stk_tag[16][12];
static char g_stk_cls[16][64];
static char g_stk_id[16][48];
static int g_nstk;
static Sty g_cur;

static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static unsigned int parse_color(const char *v) {
    while (*v == ' ' || *v == '\t') v++;
    if (*v == '#') {
        int h[6], n = 0;
        v++;
        while (n < 6 && hexv(*v) >= 0) { h[n++] = hexv(*v); v++; }
        if (n == 6) return ((((unsigned)h[0] << 4) | (unsigned)h[1]) << 16) |
                           ((((unsigned)h[2] << 4) | (unsigned)h[3]) << 8) |
                           (((unsigned)h[4] << 4) | (unsigned)h[5]);
        if (n == 3) return ((((unsigned)h[0] << 4) | (unsigned)h[0]) << 16) |
                           ((((unsigned)h[1] << 4) | (unsigned)h[1]) << 8) |
                           (((unsigned)h[2] << 4) | (unsigned)h[2]);
        return 0;
    }
    if ((v[0]=='r'||v[0]=='R') && (v[1]=='g'||v[1]=='G') && (v[2]=='b'||v[2]=='B') && v[3]=='(') {
        int r=0,g=0,b=0; const char *q=v+4;
        while (*q==' ') q++;
        while (*q>='0'&&*q<='9') r=r*10+(*q++-'0');
        while (*q==','||*q==' ') q++;
        while (*q>='0'&&*q<='9') g=g*10+(*q++-'0');
        while (*q==','||*q==' ') q++;
        while (*q>='0'&&*q<='9') b=b*10+(*q++-'0');
        if (r>255) r=255; if (g>255) g=255; if (b>255) b=255;
        if (r||g||b) return ((unsigned)r<<16)|((unsigned)g<<8)|(unsigned)b;
    }
    struct { const char *n; unsigned int c; } names[] = {
        {"black",0x000000},{"white",0xFFFFFF},{"gray",0x808080},{"red",0xDC2626},
        {"blue",0x2563EB},{"green",0x16A34A},{"orange",0xD97706},{"purple",0x7C3AED},
        {"#000",0},{"navy",0x1E3A8A},{"yellow",0xEAB308},{"cyan",0x06B6D4},{"magenta",0xD946EF},
        {"brown",0x92400E},{"pink",0xDB2777},{"violet",0x7C3AED},{"lightgray",0xD1D5DB},
        {"lightgrey",0xD1D5DB},{"darkgray",0x4B5563},{"darkgrey",0x4B5563},{"gold",0xD97706},{0,0}
    };
    for (int i = 0; names[i].n; i++) {
        int l = (int)strlen(names[i].n);
        if (strncmp(v, names[i].n, (unsigned long)l) == 0 && (v[l] == 0 || v[l] == ' ' || v[l] == ';')) return names[i].c;
    }
    return 0;
}

static void apply_decl(const char *d, int len, Sty *st) {
    int i = 0;
    while (i < len) {
        int ks = i;
        while (i < len && d[i] != ':') i++;
        if (i >= len) break;
        int ke = i++;
        int vs = i;
        while (i < len && d[i] != ';') i++;
        int ve = i;
        if (i < len) i++;
        while (ks < ke && (d[ks] == ' ' || d[ks] == '\t')) ks++;
        while (ke > ks && (d[ke - 1] == ' ' || d[ke - 1] == '\t')) ke--;
        while (vs < ve && (d[vs] == ' ' || d[vs] == '\t')) vs++;
        while (ve > vs && (d[ve - 1] == ' ' || d[ve - 1] == '\t')) ve--;
        int kn = ke - ks, vn = ve - vs;
        char vbuf[48];
        if (vn >= (int)sizeof(vbuf)) vn = (int)sizeof(vbuf) - 1;
        for (int k = 0; k < vn; k++) { char c = d[vs + k]; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a'); vbuf[k] = c; }
        vbuf[vn] = 0;
        if (kn == 5 && ci_equal_n(d + ks, "color", 5)) {
            unsigned int c = parse_color(d + vs);
            if (c) { st->color = c; st->has_col = 1; }
        } else if (kn == 11 && ci_equal_n(d + ks, "font-weight", 11)) {
            if (strstr(vbuf, "bold") || strstr(vbuf, "700") || strstr(vbuf, "800") || strstr(vbuf, "900")) st->bold = 1;
            else if (strstr(vbuf, "normal") || strstr(vbuf, "400")) st->bold = 0;
        } else if (kn == 9 && ci_equal_n(d + ks, "font-size", 9)) {
            int px = 0; const char *q = vbuf;
            while (*q >= '0' && *q <= '9') px = px * 10 + (*q++ - '0');
            if (strstr(vbuf, "px") || strstr(vbuf, "pt") || strstr(vbuf, "em")) {
                if (px >= 26) st->big = 1;
                else if (px > 0 && px <= 20) st->big = 0;
            }
        } else if (kn == 10 && ci_equal_n(d + ks, "text-align", 10)) {
            if (strstr(vbuf, "center")) st->center = 1;
            else if (strstr(vbuf, "left")) st->center = 0;
        } else if ((kn == 10 && ci_equal_n(d + ks, "background", 10)) ||
                   (kn == 16 && ci_equal_n(d + ks, "background-color", 16))) {
            unsigned int c = parse_color(d + vs);
            /* 渐变/图片底: 不支持渐变绘制, 取第一个颜色做纯色兜底(如 linear-gradient(90deg,#fff,#eef)) */
            if (!c) {
                for (int t = 0; t < vn && !c; t++) {
                    char ch = vbuf[t];
                    if (ch == '#' || (ch == 'r' && t + 4 <= vn && vbuf[t+1] == 'g' && vbuf[t+2] == 'b' && vbuf[t+3] == '(')) {
                        char probe[48]; int pl2 = vn - t; if (pl2 > 47) pl2 = 47;
                        memcpy(probe, vbuf + t, (unsigned long)pl2); probe[pl2] = 0;
                        c = parse_color(probe);
                    }
                }
            }
            if (c) { st->bgcol = c; st->has_bg = 1; }
        } else if (kn == 7 && ci_equal_n(d + ks, "display", 7)) {
            if (strstr(vbuf, "none")) st->hidden = 1;
            else if (strstr(vbuf, "block") || strstr(vbuf, "inline") || strstr(vbuf, "flex")) st->hidden = 0;
        } else if (kn == 10 && ci_equal_n(d + ks, "visibility", 10)) {
            if (strstr(vbuf, "hidden")) st->hidden = 1;
        } else if (kn == 7 && ci_equal_n(d + ks, "opacity", 7)) {
            if (vbuf[0] == '0' && (vbuf[1] == 0 || vbuf[1] == '.')) st->hidden = 1;
        } else if (kn == 12 && ci_equal_n(d + ks, "text-decoration", 12)) {
            if (strstr(vbuf, "underline")) st->underline = 1;
            else if (strstr(vbuf, "none")) st->underline = 0;
        } else if (kn == 10 && ci_equal_n(d + ks, "font-style", 10)) {
            if (strstr(vbuf, "italic") || strstr(vbuf, "oblique")) st->italic = 1;
            else if (strstr(vbuf, "normal")) st->italic = 0;
        } else if ((kn >= 6 && ci_equal_n(d + ks, "padding", 7)) || (kn >= 6 && ci_equal_n(d + ks, "margin", 6))) {
            int px = 0; const char *q = vbuf;
            while (*q >= '0' && *q <= '9') px = px * 10 + (*q++ - '0');
            if (px > 0) st->pad = (unsigned char)(px >= 24 ? 24 : (px >= 8 ? 8 : 4));
            if (kn == 6 && ci_equal_n(d + ks, "margin", 6) && strstr(vbuf, "top")) st->mt = 1;
        } else if (kn >= 6 && ci_equal_n(d + ks, "border", 6) && !(kn == 13 && ci_equal_n(d + ks, "border-radius", 13))) {
            int px = 0; const char *q = vbuf;
            while (*q >= '0' && *q <= '9') px = px * 10 + (*q++ - '0');
            if (px > 0) {
                st->has_brd = 1; st->brdcol = 0x64748Bu;
                /* 边框颜色: 从 border: 1px solid #7c3aed / rgb(...) / red 里取真实颜色(逐 token 试 parse_color) */
                for (int t = 0; t < vn; ) {
                    while (t < vn && vbuf[t] == ' ') t++;
                    int ts = t;
                    if (t + 4 <= vn && vbuf[t] == 'r' && vbuf[t+1] == 'g' && vbuf[t+2] == 'b' && vbuf[t+3] == '(') {
                        t += 4; while (t < vn && vbuf[t] != ')') t++;
                        if (t < vn) t++;
                    } else {
                        while (t < vn && vbuf[t] != ' ') t++;
                    }
                    int tl = t - ts;
                    if (tl > 0 && tl < 32) {
                        char tok[36]; memcpy(tok, vbuf + ts, (unsigned long)tl); tok[tl] = 0;
                        unsigned int cc = parse_color(tok);
                        if (cc) { st->brdcol = cc; break; }
                    }
                }
            }
        }
    }
}

static void parse_css(const char *s, int n) {
    int i = 0;
    while (i < n && g_ncss < MAX_CSS) {
        int ss = i;
        while (i < n && s[i] != '{' && s[i] != '}') i++;
        if (i >= n) break;
        if (s[i] == '}') { i++; continue; }
        int se = i++;
        int bs = i;
        while (i < n && s[i] != '}') i++;
        int be = i;
        if (i < n) i++;
        /* ?????????? */
        int a = ss;
        while (a < se) {
            int b = a;
            while (b < se && s[b] != ',') b++;
            int x = a, y = b;
            while (x < y && (s[x] == ' ' || s[x] == '\t' || s[x] == '\n' || s[x] == '\r')) x++;
            while (y > x && (s[y - 1] == ' ' || s[y - 1] == '\t' || s[y - 1] == '\n' || s[y - 1] == '\r')) y--;
            int sl = y - x;
            /* 简化伪类/属性选择器：a:hover / .btn:focus / input[type=...] 取前缀基础选择器，避免整条规则丢弃 */
            for (int k = 0; k < sl; k++) {
                char c = s[x + k];
                if (c == ':' || c == '[') { sl = k; break; }
            }
            while (sl > 0 && (s[x + sl - 1] == ' ' || s[x + sl - 1] == '\t')) sl--;
            if (sl > 0 && sl < CSS_SEL_MAX && g_ncss < MAX_CSS) {
                int ok = 1;
                for (int k = 0; k < sl; k++) {
                    char c = s[x + k];
                    if (c == '+' || c == '~' || c == '@') ok = 0;
                }
                if (ok) {
                    for (int k = 0; k < sl; k++) { char c = s[x + k]; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 32); g_css_sel[g_ncss][k] = c; }
                    g_css_sel[g_ncss][sl] = 0;
                    {
                        int has_id = 0, has_cls = 0;
                        for (int k = 0; k < sl; k++) {
                            char c = g_css_sel[g_ncss][k];
                            if (c == '#') has_id = 1;
                            else if (c == '.' || c == ' ' || c == '>') has_cls = 1;
                        }
                        g_css_spec[g_ncss] = (unsigned char)(has_id ? 3 : (has_cls ? 2 : 1));
                    }
                    Sty st; memset(&st, 0, sizeof(st));
                    apply_decl(s + bs, be - bs, &st);
                    g_css_sty[g_ncss++] = st;
                }
            }
            a = b + 1;
        }
    }
}

/* ??? HTML ?? <style> ???????? @media/@font-face? */
static void scan_css(const char *h, int n) {
    g_ncss = 0;
    if (g_extcss[0]) parse_css(g_extcss, (int)strlen(g_extcss));
    int i = 0;
    while (i + 6 < n) {
        if (h[i] == '<' && (h[i + 1] == 's' || h[i + 1] == 'S') &&
            ci_equal_n(h + i + 1, "style", 5)) {
            int j = i + 6;
            while (j < n && h[j] != '>') j++;
            if (j >= n) break;
            int cs = j + 1;
            int k = cs;
            while (k + 7 < n) {
                if (h[k] == '<' && h[k + 1] == '/' && (h[k + 2] == 's' || h[k + 2] == 'S') &&
                    ci_equal_n(h + k + 2, "style", 5)) break;
                k++;
            }
            parse_css(h + cs, k - cs);
            i = k + 7;
            continue;
        }
        i++;
    }
}

static int sel_token_is(const char *t, int tl, const char *pat, int pl) {
    return tl == pl && ci_equal_n(t, pat, (unsigned long)tl);
}
static int sel_class_has(const char *cls, const char *want) {
    int wl = (int)strlen(want); if (!wl) return 0;
    int i = 0, n = (int)strlen(cls);
    while (i < n) {
        while (i < n && cls[i] == ' ') i++;
        int st = i; while (i < n && cls[i] != ' ') i++;
        if (i - st == wl && strncmp(cls + st, want, (unsigned long)wl) == 0) return 1;
    }
    return 0;
}
static int sel_simple_match(const char *sel, int sl, const char *tag, const char *cls, const char *id) {
    while (sl > 0 && (*sel == ' ' || *sel == '\t')) { sel++; sl--; }
    while (sl > 0 && (sel[sl-1] == ' ' || sel[sl-1] == '\t')) sl--;
    if (sl <= 0) return 0;
    if (sl == 1 && sel[0] == '*') return 1;
    int p = 0;
    if (sel[0] != '.' && sel[0] != '#') {
        int ts = p; while (p < sl && sel[p] != '.' && sel[p] != '#') p++;
        char tb[20]; int tn = p - ts; if (tn > 19) tn = 19;
        for (int i = 0; i < tn; i++) { char c = sel[ts+i]; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 32); tb[i] = c; }
        tb[tn] = 0;
        if (!(tn == 1 && tb[0] == '*') && strcmp(tb, tag) != 0) return 0;
    }
    while (p < sl) {
        char c = sel[p++];
        int ts = p;
        while (p < sl && sel[p] != '.' && sel[p] != '#') p++;
        char vb[48]; int vn = p - ts; if (vn > 47) vn = 47;
        memcpy(vb, sel + ts, (unsigned long)vn); vb[vn] = 0;
        if (c == '.') { if (!sel_class_has(cls, vb)) return 0; }
        else if (c == '#') { if (!id[0] || strcmp(id, vb) != 0) return 0; }
    }
    return 1;
}
static int css_selector_match(const char *sel, const char *tag, const char *cls, const char *id) {
    /* 支持 tag / .class / #id / tag.class / 复合 .a.b / 后代选择器（空格或 > 视为后代） */
    char toks[6][32]; int nt = 0;
    const char *p = sel;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '>') p++;
        if (!*p) break;
        int n = 0;
        while (*p && *p != ' ' && *p != '\t' && *p != '>') {
            char c = *p++;
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 32);
            if (n < 31) toks[nt][n++] = c;
        }
        toks[nt][n] = 0; nt++;
        if (nt >= 6) break;
    }
    if (!nt) return 0;
    if (!sel_simple_match(toks[nt-1], (int)strlen(toks[nt-1]), tag, cls, id)) return 0;
    int ti = nt - 2;
    int d = g_nstk - 1;
    while (ti >= 0) {
        int found = 0;
        while (d >= 0) {
            if (sel_simple_match(toks[ti], (int)strlen(toks[ti]), g_stk_tag[d], g_stk_cls[d], g_stk_id[d])) { found = 1; d--; break; }
            d--;
        }
        if (!found) return 0;
        ti--;
    }
    return 1;
}

static void sty_compute(const char *tag, const char *attr_src, int attr_len, Sty *out) {
    Sty st = g_cur;
    /* ?????? */
    if (strcmp(tag, "h1") == 0 || strcmp(tag, "h2") == 0) { st.bold = 1; st.big = 1; }
    else if (strcmp(tag, "h3") == 0 || strcmp(tag, "h4") == 0 || strcmp(tag, "h5") == 0 || strcmp(tag, "h6") == 0) st.bold = 1;
    else if (strcmp(tag, "strong") == 0 || strcmp(tag, "b") == 0) st.bold = 1;
    else if (strcmp(tag, "center") == 0) st.center = 1;
    else if (strcmp(tag, "code") == 0 || strcmp(tag, "pre") == 0 || strcmp(tag, "kbd") == 0) st.code = 1;
    char cls[64]; cls[0] = 0;
    char eid[48]; eid[0] = 0;
    if (attr_src) { extract_attr(attr_src, attr_len, "class", cls, sizeof(cls)); extract_attr(attr_src, attr_len, "id", eid, sizeof(eid)); }
    for (int pass = 1; pass <= 3; pass++) {
        for (int i = 0; i < g_ncss; i++) {
            if (g_css_spec[i] != pass) continue;
            if (css_selector_match(g_css_sel[i], tag, cls, eid)) {
                Sty r = g_css_sty[i];
                if (r.has_col) { st.color = r.color; st.has_col = 1; }
                if (r.bold) st.bold = 1;
                if (r.big) st.big = 1;
                if (r.center) st.center = 1;
                if (r.code) st.code = 1;
                if (r.has_bg) { st.bgcol = r.bgcol; st.has_bg = 1; }
                if (r.hidden) st.hidden = 1;
                if (r.pad) st.pad = r.pad;
                if (r.mt) st.mt = 1;
                if (r.has_brd) { st.has_brd = 1; st.brdcol = r.brdcol; }
                if (r.italic) st.italic = 1;
                if (r.underline) st.underline = 1;
            }
        }
    }
    char inline_st[200];
    if (attr_src && extract_attr(attr_src, attr_len, "style", inline_st, sizeof(inline_st)))
        apply_decl(inline_st, (int)strlen(inline_st), &st);
    *out = st;
}

static void sty_push(const char *tag, int tn, const char *attr_src, int attr_len) {
    Sty st;
    sty_compute(tag, attr_src, attr_len, &st);
    if (g_nstk < 16) {
        int k = 0;
        for (; k < tn && k < 11; k++) g_stk_tag[g_nstk][k] = tag[k];
        g_stk_tag[g_nstk][k] = 0;
        extract_attr(attr_src, attr_len, "class", g_stk_cls[g_nstk], 64);
        extract_attr(attr_src, attr_len, "id", g_stk_id[g_nstk], 48);
        g_stk[g_nstk++] = st;
    }
    g_cur = st;
}
static void sty_pop(const char *tag) {
    if (g_nstk <= 0) return;
    if (strcmp(g_stk_tag[g_nstk - 1], tag) == 0) {
        g_nstk--;
    } else {
        int f = -1;
        for (int i = g_nstk - 1; i >= 0; i--) if (strcmp(g_stk_tag[i], tag) == 0) { f = i; break; }
        if (f < 0) return;
        g_nstk = f;
    }
    g_cur = g_nstk > 0 ? g_stk[g_nstk - 1] : (Sty){0};
}
static int sty_tag_tracked(const char *tag) {
    static const char *t[] = { "p","div","h1","h2","h3","h4","h5","h6","center","strong","b",
        "em","i","span","code","pre","kbd","a","li","td","th","blockquote","section","article",
        "header","footer","body","html","ul","ol","table",0 };
    for (int i = 0; t[i]; i++) if (strcmp(tag, t[i]) == 0) return 1;
    return 0;
}
static void sty_sync(void) {
    g_cur_sty = (unsigned char)((g_cur.bold ? STY_BOLD : 0) | (g_cur.big ? STY_BIG : 0) |
                                (g_cur.center ? STY_CENTER : 0) | (g_cur.code ? STY_CODE : 0) |
                                (g_cur.italic ? STY_ITAL : 0) | (g_cur.underline ? STY_UND : 0));
    g_cur_col = g_cur.has_col ? g_cur.color : 0;
    g_cur_bg = g_cur.has_bg ? g_cur.bgcol : 0;
    g_cur_brd = g_cur.has_brd ? g_cur.brdcol : 0;
    g_cur_pad = g_cur.pad;
}

/* 链接 id 编码：0..9 → '0'..'9'，10..19 → 'A'..'J' */
static char link_id_char(int id) {
    return id < 10 ? (char)('0' + id) : (char)('A' + id - 10);
}
static int link_id_from_char(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'J') return c - 'A' + 10;
    return -1;
}

/* 把 HTML 转成纯文本；<a href> 链接登记并在文本里插入标记 */
static void html_to_text(const char *h, int n) {
    g_txt_len = 0;
    g_nimg = 0;
    g_nstk = 0;
    memset(&g_cur, 0, sizeof(g_cur));
    g_cur_sty = 0; g_cur_col = 0;
    scan_css(h, n);
    int skip = 0;          /* 1 = script, 2 = style, 3 = head */
    int last_space = 1;
    int i = 0;
    while (i < n) {
        char c = h[i];
        if (c == '<') {
            if (i + 4 <= n && strncmp(h + i, "<!--", 4) == 0) {
                const char *e = strstr(h + i + 4, "-->");
                if (!e) break;
                i = (int)(e - h) + 3;
                continue;
            }
            int j = i + 1;
            int close = 0;
            if (j < n && h[j] == '/') { close = 1; j++; }
            int ts = j;
            while (j < n && ((h[j] >= 'a' && h[j] <= 'z') || (h[j] >= 'A' && h[j] <= 'Z') ||
                             (h[j] >= '0' && h[j] <= '9') || h[j] == '-')) j++;
            int tn = j - ts;
            char tag[12];
            if (tn > 10) tn = 10;
            for (int k = 0; k < tn; k++) {
                char ch = h[ts + k];
                if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
                tag[k] = ch;
            }
            tag[tn] = 0;
            int selfclose = 0;
            while (j < n && h[j] != '>') {
                if (h[j] == '/' && j + 1 < n && h[j + 1] == '>') selfclose = 1;
                j++;
            }
            int tag_len = j - ts;
            i = (j < n) ? j + 1 : n;

            if (strcmp(tag, "script") == 0 && !close && !selfclose) { skip = 1; continue; }
            if (strcmp(tag, "style") == 0 && !close && !selfclose) { skip = 2; continue; }
            if (strcmp(tag, "head") == 0 && !close && !selfclose)   { skip = 3; continue; }
            if (skip) {
                if ((skip == 1 && strcmp(tag, "script") == 0 && close) ||
                    (skip == 2 && strcmp(tag, "style") == 0 && close) ||
                    (skip == 3 && strcmp(tag, "head") == 0 && close)) skip = 0;
                continue;
            }

            /* 隐藏栈：关闭标签先出栈；隐藏期间标签与文本都丢弃 */
            if (close) hidden_close(tag, tn);
            if (g_nhidden > 0) continue;

            /* ??????????/????????????????? */
            if (!close && !selfclose && sty_tag_tracked(tag)) {
                sty_push(tag, tn, h + ts, tag_len);
                sty_sync();
                if (g_cur.hidden) { hidden_open(tag, tn); continue; }
            } else if (close && sty_tag_tracked(tag))
                sty_pop(tag);
            sty_sync();

            if (strcmp(tag, "a") == 0 && !close) {
                /* 打开链接标签：登记 href，插入开始标记 */
                char href[128];
                if (extract_href(h + ts, tag_len, href, sizeof(href)) && g_nlinks < MAX_LINKS) {
                    strncpy(g_link_href[g_nlinks], href, 127);
                    g_link_href[g_nlinks][127] = 0;
                    add_txt(MK_LINK_START);
                    add_txt(link_id_char(g_nlinks));
                    g_nlinks++;
                }
                continue;
            }
            if (strcmp(tag, "a") == 0 && close) {
                add_txt(MK_LINK_END);
                continue;
            }

            if (strcmp(tag, "input") == 0 && !close) {
                char ty[24], ph[96], ti[96], al[96];
                ty[0] = ph[0] = ti[0] = al[0] = 0;
                extract_attr(h + ts, tag_len, "type", ty, sizeof(ty));
                if (!(ty[0] && (ci_equal_n(ty, "hidden", 6) || ci_equal_n(ty, "checkbox", 8) || ci_equal_n(ty, "radio", 5)))) {
                    extract_attr(h + ts, tag_len, "placeholder", ph, sizeof(ph));
                    extract_attr(h + ts, tag_len, "title", ti, sizeof(ti));
                    extract_attr(h + ts, tag_len, "aria-label", al, sizeof(al));
                    if (ci_equal_n(ty, "submit", 6)) {
                        if (g_txt_len > 0 && g_txt[g_txt_len - 1] != '\n') add_txt('\n');
                        add_str("[ "); if (ti[0]) add_str(ti); else if (ph[0]) add_str(ph); else if (al[0]) add_str(al); else add_str("提交"); add_str(" ]");
                        add_txt('\n'); last_space = 1;
                    } else if (ph[0] || ti[0] || al[0] || ci_equal_n(ty, "search", 6) || ci_equal_n(ty, "text", 4)) {
                        if (g_txt_len > 0 && g_txt[g_txt_len - 1] != '\n') add_txt('\n');
                        add_str("[ 搜索框: ");
                        if (ph[0]) add_str(ph); else if (ti[0]) add_str(ti); else if (al[0]) add_str(al); else add_str("输入搜索词");
                        add_str(" ]");
                        add_txt('\n'); last_space = 1;
                    }
                }
                continue;
            }
            /* ????? src/alt??????????????? PNG ?????? */
            if (strcmp(tag, "img") == 0 && !close) {
                char src[128], alt[48];
                src[0] = alt[0] = 0;
                extract_attr(h + ts, tag_len, "src", src, sizeof(src));
                extract_attr(h + ts, tag_len, "alt", alt, sizeof(alt));
                if (g_nimg < 8) {
                    strncpy(g_img[g_nimg].src, src, sizeof(g_img[0].src) - 1);
                    g_img[g_nimg].src[sizeof(g_img[0].src) - 1] = 0;
                    strncpy(g_img[g_nimg].alt, alt, sizeof(g_img[0].alt) - 1);
                    g_img[g_nimg].alt[sizeof(g_img[0].alt) - 1] = 0;
                    g_img[g_nimg].w = 0; g_img[g_nimg].h = 0;
                    if (g_txt_len > 0 && g_txt[g_txt_len - 1] != '\n') add_txt('\n');
                    add_txt(MK_IMG);
                    add_txt(link_id_char(g_nimg));
                    add_txt('\n');
                    g_nimg++;
                    last_space = 1;
                }
                continue;
            }

            /* 内联 display:none：压栈隐藏整段 */
            if (!close && !selfclose && style_hidden(h + ts, tag_len)) {
                hidden_open(tag, tn);
                continue;
            }

            if (strcmp(tag, "br") == 0) {
                if (g_txt_len > 0 && g_txt[g_txt_len - 1] != '\n') add_txt('\n');
                last_space = 1;
                continue;
            }
            if (strcmp(tag, "hr") == 0) {
                if (g_txt_len > 0 && g_txt[g_txt_len - 1] != '\n') add_txt('\n');
                add_txt(MK_HR);
                add_txt('\n');
                last_space = 1;
                continue;
            }
            if (is_block_tag(tag, tn)) {
                if (g_txt_len > 0 && g_txt[g_txt_len - 1] != '\n') add_txt('\n');
                if (strcmp(tag, "li") == 0 && !close) { add_txt('-'); add_txt(' '); }
                last_space = 1;
            } else if (strcmp(tag, "td") == 0 || strcmp(tag, "th") == 0) {
                if (g_txt_len > 0 && g_txt[g_txt_len - 1] != '\n') add_txt(' ');
                last_space = 1;
            }
            /* b/strong/i/em/u 等内联标签：只保留文本，不加标记 */
            continue;
        }
        if (skip || g_nhidden > 0) { i++; continue; }
        if (c == '&') {
            int used = 0;
            decode_entity(h + i + 1, n - i - 1, &used);
            if (used) { i += 1 + used; last_space = 0; continue; }
        }
        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
            if (!last_space) { add_txt(' '); last_space = 1; }
            i++;
            continue;
        }
        add_txt(c);
        last_space = 0;
        i++;
    }

    /* ???????????????? */
    int w = 0, nl = 0;
    for (int r = 0; r < g_txt_len; r++) {
        char ch = g_txt[r];
        if (ch == '\n') {
            while (w > 0 && g_txt[w - 1] == ' ') w--;
            if (nl >= 2) continue;
            nl++;
        } else if (ch != ' ') nl = 0;
        g_txt[w] = ch;
        g_tsty[w] = g_tsty[r];
        g_tcol[w] = g_tcol[r];
        w++;
    }
    while (w > 0 && (g_txt[w - 1] == '\n' || g_txt[w - 1] == ' ')) w--;
    g_txt_len = w;
    g_txt[g_txt_len] = 0;
}

static int cp_width(const char *s, int *adv) {
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80) { *adv = 1; return (c == '\t') ? 32 : 8; }
    if ((c & 0xE0) == 0xC0) { *adv = 2; return 8; }
    if ((c & 0xF0) == 0xE0) { *adv = 3; return 16; }
    *adv = 4; return 16;
}

/* 相对/绝对地址合并：base 为当前页 URL，href 为链接 */
static void url_join(const char *base, const char *href, char *out, int cap) {
    out[0] = 0;
    if (!href || !href[0]) { strncpy(out, base, (unsigned long)(cap - 1)); out[cap - 1] = 0; return; }
    if (strstr(href, "http://") == href || strstr(href, "https://") == href) {
        strncpy(out, href, (unsigned long)(cap - 1)); out[cap - 1] = 0; return;
    }
    if (href[0] == '/' && href[1] == '/') {
        const char *sch = strstr(base, "https://") == base ? "https:" : "http:";
        snprintf(out, cap, "%s:%s", sch, href); return;
    }
    char sch[8], host[128], dir[256];
    sch[0] = host[0] = dir[0] = 0;
    const char *bs = base;
    const char *p = strstr(base, "://");
    if (p) {
        int sl = (int)(p - base);
        if (sl < (int)sizeof(sch)) { strncpy(sch, base, (unsigned long)sl); sch[sl] = 0; }
        bs = p + 3;
    }
    const char *slash = strchr(bs, '/');
    if (slash) {
        int hl = (int)(slash - bs);
        if (hl < (int)sizeof(host)) { strncpy(host, bs, (unsigned long)hl); host[hl] = 0; }
        const char *last = slash;
        const char *q = slash + 1;
        while ((q = strchr(q, '/')) != 0) { last = q; q++; }
        int dl = (int)(last - slash);
        if (dl < (int)sizeof(dir)) { strncpy(dir, slash, (unsigned long)dl); dir[dl] = 0; }
    } else {
        strncpy(host, bs, sizeof(host) - 1); host[sizeof(host) - 1] = 0;
    }
    char path[400];
    if (href[0] == '/') snprintf(path, sizeof(path), "%s", href);
    else snprintf(path, sizeof(path), "%s/%s", dir[0] ? dir : "", href);
    /* 去掉 query/hash 后再规范化 . 与 ..，保留 query */
    char qpart[160]; qpart[0] = 0;
    char *qq = strchr(path, '?'); if (!qq) qq = strchr(path, '#');
    if (qq) { strncpy(qpart, qq, sizeof(qpart) - 1); qpart[sizeof(qpart) - 1] = 0; *qq = 0; }
    char norm[400]; int nl = 0;
    const char *rp = path;
    while (*rp) {
        while (*rp == '/') rp++;
        if (!*rp) break;
        const char *seg = rp; while (*rp && *rp != '/') rp++;
        int sln = (int)(rp - seg);
        if (sln == 1 && seg[0] == '.') continue;
        if (sln == 2 && seg[0] == '.' && seg[1] == '.') {
            while (nl > 0 && norm[nl-1] != '/') nl--;
            if (nl > 0) nl--;
            continue;
        }
        if (nl + sln + 2 < (int)sizeof(norm)) { norm[nl++] = '/'; memcpy(norm + nl, seg, (unsigned long)sln); nl += sln; }
    }
    norm[nl] = 0;
    if (!nl) { norm[0] = '/'; norm[1] = 0; nl = 1; }
    snprintf(out, cap, "%s://%s%s%s", sch[0] ? sch : "http", host, norm, qpart);
}

/* 把地址补全为完整 URL */
static void normalize_url(const char *in, char *out, int cap) {
    if (strstr(in, "://") == 0) snprintf(out, cap, "http://%s", in);
    else strncpy(out, in, cap - 1);
    out[cap - 1] = 0;
}

static void reflow(int width) {
    g_nlines = 0;
    for (int k = 0; k < MAX_LINES; k++) {
        g_line_link[k] = -1; g_line_lx0[k] = 0; g_line_lx1[k] = 0;
        g_line_img[k] = -1; g_line_hr[k] = 0; g_line_sty[k] = 0; g_line_col[k] = 0;
        g_line_bg[k] = 0; g_line_brd[k] = 0; g_line_pad[k] = 0;
    }
    int i = 0;
    int cur_link = -1;
    while (i < g_txt_len && g_nlines < MAX_LINES) {
        /* ????????? */
        if (g_txt[i] == MK_IMG && i + 1 < g_txt_len) {
            int id = link_id_from_char(g_txt[i + 1]);
            if (id < 0 || id >= g_nimg) id = -1;
            g_lines[g_nlines].off = i + 2;
            g_lines[g_nlines].len = 0;
            g_line_img[g_nlines] = id;
            g_nlines++;
            i += 2;
            while (i < g_txt_len && g_txt[i] != '\n') i++;
            if (i < g_txt_len) i++;
            continue;
        }
        /* ????? */
        if (g_txt[i] == MK_HR) {
            g_lines[g_nlines].off = i + 1;
            g_lines[g_nlines].len = 0;
            g_line_hr[g_nlines] = 1;
            g_nlines++;
            i++;
            if (i < g_txt_len && g_txt[i] == '\n') i++;
            continue;
        }
        int start = i, x = 0;
        int link_x0 = -1, link_x1 = -1;
        unsigned char lsty = 0;
        unsigned int lcol = 0;
        int have_col = 0;
        unsigned int lbg = 0, lbrd = 0;
        unsigned char lpad = 0;
        while (i < g_txt_len && g_txt[i] != '\n') {
            if (g_txt[i] == MK_LINK_START) {
                int id = link_id_from_char(g_txt[i + 1]);
                cur_link = id;
                i += 2;
                continue;
            }
            if (g_txt[i] == MK_LINK_END) { cur_link = -1; i++; continue; }
            if (g_txt[i] == MK_IMG || g_txt[i] == MK_HR) break;
            int adv = 1, w = cp_width(g_txt + i, &adv);
            if (x + w > width && i > start) break;
            if (cur_link >= 0) {
                if (link_x0 < 0) link_x0 = x;
                link_x1 = x + w;
            }
            lsty |= g_tsty[i];
            if (!have_col && g_tcol[i]) { lcol = g_tcol[i]; have_col = 1; }
            if (!lbg && g_tbg[i]) lbg = g_tbg[i];
            if (!lbrd && g_tbrd[i]) lbrd = g_tbrd[i];
            if (!lpad && g_tpad[i]) lpad = g_tpad[i];
            i += adv;
            if (i > g_txt_len) i = g_txt_len;
            x += w;
            if (cur_link >= 0) g_line_link[g_nlines] = cur_link;
        }
        int len = i - start;
        while (len > 0 && (g_txt[start] == MK_LINK_START || g_txt[start] == MK_LINK_END)) { start++; len--; }
        while (len > 0 && g_txt[start + len - 1] == ' ') len--;
        g_lines[g_nlines].off = start;
        g_lines[g_nlines].len = len;
        g_line_lx0[g_nlines] = link_x0;
        g_line_lx1[g_nlines] = link_x1;
        g_line_sty[g_nlines] = len > 0 ? lsty : 0;
        g_line_col[g_nlines] = have_col ? lcol : 0;
        g_line_bg[g_nlines] = lbg;
        g_line_brd[g_nlines] = lbrd;
        g_line_pad[g_nlines] = lpad;
        g_nlines++;
        if (i < g_txt_len && g_txt[i] == '\n') i++;
        else if (i == start && i < g_txt_len) i += 1;
    }
    if (g_scroll > g_nlines - 1) g_scroll = g_nlines - 1;
    if (g_scroll < 0) g_scroll = 0;
}

/* ??????????? PNG IHDR ????????????? */
/* 把解码后的 RGBA 像素降采样到 32x16 显示网格 */
static void put_px(int k, int x, int y, int w, int h, unsigned int rgb) {
    if (x < 0 || y < 0 || x >= w || y >= h) return;
    int cx = x * IMGW / w, cy = y * IMGH / h;
    if (cx >= IMGW) cx = IMGW - 1;
    if (cy >= IMGH) cy = IMGH - 1;
    unsigned char *p = &g_imgpx[k][(cy * IMGW + cx) * 3];
    p[0] = (unsigned char)(rgb >> 16); p[1] = (unsigned char)(rgb >> 8); p[2] = (unsigned char)rgb;
}
/* BMP 24/32 位未压缩 */
static int decode_bmp(int k, const unsigned char *b, int n, int *ow, int *oh) {
    if (n < 54 || b[0] != 'B' || b[1] != 'M') return 0;
    int off = (int)b[10] | ((int)b[11] << 8) | ((int)b[12] << 16) | ((int)b[13] << 24);
    int w = (int)b[18] | ((int)b[19] << 8) | ((int)b[20] << 16) | ((int)b[21] << 24);
    int h = (int)b[22] | ((int)b[23] << 8) | ((int)b[24] << 16) | ((int)b[25] << 24);
    int bpp = (int)b[28] | ((int)b[29] << 8);
    if (w <= 0 || w > 512 || h == 0 || h < -512 || h > 512 || (bpp != 24 && bpp != 32)) return 0;
    int topdown = h < 0; if (h < 0) h = -h;
    int stride = ((w * bpp / 8) + 3) & ~3;
    if (off < 0 || off + stride * h > n) return 0;
    for (int y = 0; y < h; y++) {
        int sy = topdown ? y : (h - 1 - y);
        const unsigned char *row = b + off + sy * stride;
        for (int x = 0; x < w; x++) {
            const unsigned char *q = row + x * (bpp / 8);
            put_px(k, x, y, w, h, ((unsigned)q[2] << 16) | ((unsigned)q[1] << 8) | q[0]);
        }
    }
    g_haspx[k] = 1; *ow = w; *oh = h; return 1;
}
/* PNG 8-bit RGB/RGBA 非隔行，zlib stored 块（压缩级别 0，测试服务即此格式） */
static int decode_png_stored(int k, const unsigned char *b, int n, int *ow, int *oh) {
    if (n < 40 || b[0] != 0x89 || b[1] != 'P' || b[2] != 'N' || b[3] != 'G') return 0;
    if (b[12] != 'I' || b[13] != 'H' || b[14] != 'D' || b[15] != 'R') return 0;
    int w = ((int)b[16] << 24) | ((int)b[17] << 16) | ((int)b[18] << 8) | b[19];
    int h = ((int)b[20] << 24) | ((int)b[21] << 16) | ((int)b[22] << 8) | b[23];
    int depth = b[24], ctype = b[25];
    if (w <= 0 || h <= 0 || w > 512 || h > 512 || depth != 8 || (ctype != 2 && ctype != 6)) return 0;
    int ch = ctype == 6 ? 4 : 3;
    int stride = w * ch;
    static unsigned char raw[70000];
    int rl = 0, pos = 8;
    while (pos + 12 <= n) {
        int len = ((int)b[pos] << 24) | ((int)b[pos + 1] << 16) | ((int)b[pos + 2] << 8) | b[pos + 3];
        const unsigned char *typ = b + pos + 4;
        if (len < 0 || pos + 12 + len > n) return 0;
        if (typ[0] == 'I' && typ[1] == 'D' && typ[2] == 'A' && typ[3] == 'T') {
            const unsigned char *d = b + pos + 8;
            if (len < 2 || d[0] != 0x78) return 0;
            int q = 2;
            while (q + 4 <= len) {
                int bl = d[q] | (d[q + 1] << 8);
                unsigned char fl = d[q + 2];
                if (fl != 0) return 0; /* 仅 stored 块 */
                if (q + 5 + bl > len || rl + bl > (int)sizeof(raw)) break;
                memcpy(raw + rl, d + q + 5, (unsigned long)bl); rl += bl; q += 5 + bl;
            }
        }
        if (typ[0] == 'I' && typ[1] == 'E' && typ[2] == 'N' && typ[3] == 'D') break;
        pos += 12 + len;
    }
    if (rl < (stride + 1) * h) return 0;
    static unsigned char cur[2048];
    for (int y = 0; y < h; y++) {
        const unsigned char *src = raw + y * (stride + 1);
        unsigned char f = src[0];
        for (int x = 0; x < stride; x++) {
            int a = (x >= ch) ? cur[x - ch] : 0;
            int u = (y > 0) ? cur[x] : 0;
            int c = (x >= ch && y > 0) ? cur[x - ch] : 0;
            if (f == 1) cur[x] = (unsigned char)(src[1 + x] + a);
            else if (f == 2) cur[x] = (unsigned char)(src[1 + x] + u);
            else if (f == 3) cur[x] = (unsigned char)(src[1 + x] + ((a + u) >> 1));
            else if (f == 4) {
                int p = a + u - c, pa = p - a, pb = p - u, pc = p - c;
                int pr = (pa <= pb && pa <= pc) ? a : (pb <= pc ? u : c);
                cur[x] = (unsigned char)(src[1 + x] + pr);
            } else cur[x] = src[1 + x];
        }
        for (int x = 0; x < w; x++)
            put_px(k, x, y, w, h, ((unsigned)cur[x * ch] << 16) | ((unsigned)cur[x * ch + 1] << 8) | cur[x * ch + 2]);
    }
    g_haspx[k] = 1; *ow = w; *oh = h; return 1;
}
static void html_entity_decode(const char *in, char *out, int cap) {
    int o = 0;
    for (int i = 0; in[i] && o < cap - 1; ) {
        if (in[i] == '&') {
            if (ci_equal_n(in + i, "&amp;", 5)) { out[o++] = '&'; i += 5; continue; }
            if (ci_equal_n(in + i, "&quot;", 6)) { out[o++] = '"'; i += 6; continue; }
            if (ci_equal_n(in + i, "&#39;", 5) || ci_equal_n(in + i, "&apos;", 6)) { out[o++] = '\''; i += (in[i+4]==';'?5:6); continue; }
            if (ci_equal_n(in + i, "&lt;", 4)) { out[o++] = '<'; i += 4; continue; }
            if (ci_equal_n(in + i, "&gt;", 4)) { out[o++] = '>'; i += 4; continue; }
        }
        out[o++] = in[i++];
    }
    out[o] = 0;
}
static char g_dom[RAW_CAP + 4096];
static int  g_dom_len;
static void load_external_css(void) {
    g_extcss[0] = 0; g_nlinkcss = 0;
    int n = g_dom_len, i = 0;
    while (i + 5 < n && g_nlinkcss < 6) {
        if (g_dom[i] == '<' && ci_equal_n(g_dom + i + 1, "link", 4) &&
            (g_dom[i+5] == ' ' || g_dom[i+5] == '\t' || g_dom[i+5] == '\n' || g_dom[i+5] == '\r')) {
            int gt = i + 5; while (gt < n && g_dom[gt] != '>') gt++;
            if (gt >= n) break;
            char rel[40], href[220], dec[220];
            int has_rel = extract_attr(g_dom + i + 1, gt - (i + 1), "rel", rel, sizeof(rel));
            int has_href = extract_attr(g_dom + i + 1, gt - (i + 1), "href", href, sizeof(href));
            int is_css = 0;
            if (has_rel) { for (int r = 0; rel[r]; r++) { char c=rel[r]; if(c>='A'&&c<='Z')c=(char)(c-'A'+32); rel[r]=c; } if (strstr(rel, "stylesheet")) is_css = 1; }
            if (is_css && has_href) {
                html_entity_decode(href, dec, sizeof(dec));
                char u[300]; url_join(g_cur_url, dec, u, sizeof(u));
                if (strstr(u, "http://") == u || strstr(u, "https://") == u) {
                    static char cssbuf[8192]; int cn = 0;
                    if (wjz_user_http_get(u, cssbuf, (int)sizeof(cssbuf) - 1, &cn, 3000) == 0 && cn > 0) {
                        int el = (int)strlen(g_extcss);
                        if (el + cn + 2 < (int)sizeof(g_extcss)) { memcpy(g_extcss + el, cssbuf, (unsigned long)cn); g_extcss[el + cn] = '\n'; g_extcss[el + cn + 1] = 0; g_nlinkcss++; }
                    }
                }
            }
            i = gt + 1; continue;
        }
        i++;
    }
}
static void fetch_img_dims(void) {
    for (int k = 0; k < g_nimg && k < 8; k++) {
        if (g_img[k].w > 0) continue;
        if (strncmp(g_img[k].src, "https://", 8) == 0) continue;
        char u[200];
        url_join(g_cur_url, g_img[k].src, u, sizeof(u));
        if (strncmp(u, "http://", 7) != 0) continue;
        int n = 0;
        int rc = wjz_user_http_get(u, g_imgtmp, (int)sizeof(g_imgtmp) - 1, &n, 3500);
        if (rc != 0 || n < 24) continue;
        const unsigned char *b = (const unsigned char *)g_imgtmp;
        int iw = 0, ih = 0;
        if (b[0] == 'B' && b[1] == 'M') decode_bmp(k, b, n, &iw, &ih);
        else decode_png_stored(k, b, n, &iw, &ih);
        if (iw > 0) { g_img[k].w = iw; g_img[k].h = ih; }
    }
}

/* ── v4 内联 <script>：内核 JS_EVAL + QuickJS + 最小 DOM 桥 ─────────────
 * 通过新增 syscall 53 调用 /bin/quickjs -e，捕获 stdout 标记行：
 *   @@L hex(console.log) / @@E hex(错误) / @@W hex(document.write HTML)
 *   @@S hex(id):hex(prop):hex(value)  （textContent / innerHTML）
 * 脚本报错只记录并显示红色提示，不阻断正文渲染。 */
static char g_jslog[900];
static int  g_jslog_len;
static char g_jserr[256];
static int  g_nscript;
typedef struct { char id[40]; char prop[12]; char val[300]; } JsMut;
static JsMut g_jmut[12];
static int g_njmut;

static int hxval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int hex_decode(const char *h, int n, char *out, int cap) {
    int o = 0;
    for (int i = 0; i + 1 < n && o < cap - 1; i += 2) {
        int a = hxval(h[i]), b = hxval(h[i + 1]);
        if (a < 0 || b < 0) break;
        out[o++] = (char)((a << 4) | b);
    }
    out[o] = 0;
    return o;
}
static void js_log_add(const char *s) {
    int l = (int)strlen(s);
    if (g_jslog_len + l + 2 >= (int)sizeof(g_jslog)) return;
    memcpy(g_jslog + g_jslog_len, s, (unsigned long)l);
    g_jslog_len += l;
    g_jslog[g_jslog_len++] = '\n';
    g_jslog[g_jslog_len] = 0;
}
static void js_parse_output(const char *out, char *wbuf, int wcap, int *wlen) {
    int i = 0;
    while (out[i]) {
        int ls = i;
        while (out[i] && out[i] != '\n' && out[i] != '\r') i++;
        int le = i;
        while (out[i] == '\n' || out[i] == '\r') i++;
        if (le - ls < 5 || out[ls] != '@' || out[ls + 1] != '@') continue;
        char k = out[ls + 2];
        const char *payload = out + ls + 4; /* skip @@X: */
        int plen = le - (ls + 4);
        if (k == 'L') {
            char tmp[256]; hex_decode(payload, plen, tmp, sizeof(tmp)); js_log_add(tmp);
        } else if (k == 'E') {
            hex_decode(payload, plen, g_jserr, sizeof(g_jserr));
        } else if (k == 'W') {
            char tmp[1024]; int tl = hex_decode(payload, plen, tmp, sizeof(tmp));
            if (*wlen + tl < wcap - 1) { memcpy(wbuf + *wlen, tmp, (unsigned long)tl); *wlen += tl; wbuf[*wlen] = 0; }
        } else if (k == 'S' && g_njmut < 12) {
            const char *p1 = payload;
            const char *e1 = payload; while (e1 < out + le && *e1 != ':') e1++;
            if (e1 >= out + le) continue;
            const char *p2 = e1 + 1, *e2 = p2; while (e2 < out + le && *e2 != ':') e2++;
            if (e2 >= out + le) continue;
            JsMut *m = &g_jmut[g_njmut];
            hex_decode(p1, (int)(e1 - p1), m->id, sizeof(m->id));
            hex_decode(p2, (int)(e2 - p2), m->prop, sizeof(m->prop));
            hex_decode(e2 + 1, (int)((out + le) - (e2 + 1)), m->val, sizeof(m->val));
            g_njmut++;
        }
    }
}

/* 扫描当前 DOM 生成 JS 侧元素索引(供 querySelector/querySelectorAll/getElementsByClassName 用):
 *   ['id','tag','class'], ...
 * 只收录带 id 属性的元素(没有 id 的元素在 C 侧无法定位回写, 是明确边界)。 */
static void dom_registry(char *out, int cap) {
    int o = 0, cnt = 0;
    out[0] = 0;
    int n = g_dom_len;
    for (int i = 0; i + 2 < n && cnt < 24; i++) {
        if (g_dom[i] != '<') continue;
        int c2 = i + 1;
        if (g_dom[c2] == '/' || g_dom[c2] == '!' || g_dom[c2] == '?') continue;
        int ts = c2;
        while (ts < n && ((g_dom[ts] >= 'a' && g_dom[ts] <= 'z') || (g_dom[ts] >= 'A' && g_dom[ts] <= 'Z') || (g_dom[ts] >= '0' && g_dom[ts] <= '9'))) ts++;
        if (ts == c2) continue;
        int gt = ts;
        while (gt < n && g_dom[gt] != '>') gt++;
        if (gt >= n) break;
        char id[40], cls[64];
        if (!extract_attr(g_dom + ts, gt - ts, "id", id, sizeof(id)) || !id[0]) { i = gt; continue; }
        cls[0] = 0;
        extract_attr(g_dom + ts, gt - ts, "class", cls, sizeof(cls));
        char tag[12]; int tl = ts - c2; if (tl > 10) tl = 10;
        for (int k = 0; k < tl; k++) { char c = g_dom[c2 + k]; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 32); tag[k] = c; }
        tag[tl] = 0;
        for (int k = 0; id[k]; k++) if (id[k] == '\'' || id[k] == '"' || id[k] == '\\') id[k] = '_';
        for (int k = 0; cls[k]; k++) if (cls[k] == '\'' || cls[k] == '"' || cls[k] == '\\') cls[k] = '_';
        if (o + 96 < cap) {
            o += snprintf(out + o, (unsigned long)(cap - o), "%s['%s','%s','%s']", cnt ? "," : "", id, tag, cls);
            cnt++;
        }
        i = gt;
    }
}

static void js_run_one(const char *src, int slen, char *wbuf, int wcap, int *wlen) {
    static const char pre[] =
        "function __2(c){var h=c.toString(16);return h.length<2?'0'+h:h;}"
        "function __h(s){s=String(s);var o='';for(var i=0;i<s.length;i++){var c=s.charCodeAt(i);"
        "if(c<128)o+=__2(c);else if(c<2048)o+=__2(192|(c>>6))+__2(128|(c&63));"
        "else o+=__2(224|(c>>12))+__2(128|((c>>6)&63))+__2(128|(c&63));}return o;}"
        "var __w='';var __els={};var __ev={};"
        "function __reg(id){for(var i=0;i<__REG.length;i++)if(__REG[i][0]===id)return __REG[i];return null;}"
        "function __cl(s,c){if(!c)return false;var a=(' '+String(s)+' ').split(' ');for(var i=0;i<a.length;i++)if(a[i]===c)return true;return false;}"
        "function __qsall(sel){sel=String(sel);var out=[];var i,r;if(sel.length>1&&sel.charAt(0)==='#'){out.push(__el(sel.substring(1)));return out;}"
        "if(sel.length>1&&sel.charAt(0)==='.'){var cn=sel.substring(1);for(i=0;i<__REG.length;i++){r=__REG[i];if(r[0]&&__cl(r[2],cn))out.push(__el(r[0]));}return out;}"
        "var p2=sel.indexOf('.');if(p2>0){var tn=sel.substring(0,p2).toLowerCase(),cn2=sel.substring(p2+1);for(i=0;i<__REG.length;i++){r=__REG[i];if(r[0]&&String(r[1]).toLowerCase()===tn&&__cl(r[2],cn2))out.push(__el(r[0]));}return out;}"
        "var tl=sel.toLowerCase();for(i=0;i<__REG.length;i++){r=__REG[i];if(r[0]&&String(r[1]).toLowerCase()===tl)out.push(__el(r[0]));}return out;}"
        "function __el(id){if(!__els[id]){var __r=__reg(id);var __e={id:id||'',tagName:__r?String(__r[1]).toUpperCase():'DIV',_t:'',_h:'',_s:'',_c:__r?__r[2]:'',style:{},"
        "set textContent(v){this._t=String(v);print('@@S:'+__h(this.id)+':'+__h('t')+':'+__h(this._t));},"
        "get textContent(){return this._t;},"
        "set innerText(v){this._t=String(v);print('@@S:'+__h(this.id)+':'+__h('t')+':'+__h(this._t));},"
        "get innerText(){return this._t;},"
        "set innerHTML(v){this._h=String(v);print('@@S:'+__h(this.id)+':'+__h('h')+':'+__h(this._h));},"
        "get innerHTML(){return this._h;},"
        "set className(v){this._c=String(v);print('@@S:'+__h(this.id)+':'+__h('c')+':'+__h(this._c));},"
        "get className(){return this._c;},"
        "setAttribute:function(n,v){n=String(n).toLowerCase();v=String(v);if(n==='style'){this._s=v;print('@@S:'+__h(this.id)+':'+__h('s')+':'+__h(v));}else if(n==='class'){this.className=v;}return v;},"
        "getAttribute:function(n){n=String(n).toLowerCase();if(n==='id')return this.id;if(n==='style')return this._s;if(n==='class')return this._c;return null;},"
        "addEventListener:function(ev,fn){if(typeof fn==='function'){try{fn({type:ev,target:this});}catch(e){print('@@E:'+__h((e&&e.message)?e.message:e));}}},"
        "removeEventListener:function(){},appendChild:function(c){return c;}};__els[id]=__e;}return __els[id];}"
        "var document={_title:'',title:'',write:function(){for(var i=0;i<arguments.length;i++)__w+=String(arguments[i]);},"
        "getElementById:function(id){return __el(id);},"
        "querySelector:function(sel){var __a=__qsall(sel);return __a.length?__a[0]:null;},"
        "querySelectorAll:function(sel){return __qsall(sel);},"
        "getElementsByClassName:function(cn){return __qsall('.'+String(cn));},"
        "createElement:function(t){return {tagName:String(t).toUpperCase(),style:{},setAttribute:function(){},addEventListener:function(){},appendChild:function(){}};},"
        "addEventListener:function(n,f){if(typeof f==='function')__ev[String(n)]=f;},removeEventListener:function(){}};"
        "function __fire(n){if(typeof __ev[n]==='function'){try{__ev[n]({type:n,target:document});}catch(e){print('@@E:'+__h((e&&e.message)?e.message:e));}}}"
        "var console={log:function(){var a=[];for(var i=0;i<arguments.length;i++)a.push(String(arguments[i]));print('@@L:'+__h(a.join(' ')));},"
        "warn:function(){var a=[];for(var i=0;i<arguments.length;i++)a.push(String(arguments[i]));print('@@L:'+__h('WARN '+a.join(' ')));},"
        "info:function(){var a=[];for(var i=0;i<arguments.length;i++)a.push(String(arguments[i]));print('@@L:'+__h(a.join(' ')));},"
        "error:function(){var a=[];for(var i=0;i<arguments.length;i++)a.push(String(arguments[i]));print('@@L:'+__h('ERR '+a.join(' ')));}};"
        "var window={document:document,location:{href:''},addEventListener:document.addEventListener};"
        "function __camel(k){var o='';for(var i=0;i<k.length;i++){var c=k.charAt(i);if(c>='A'&&c<='Z')o+='-'+String.fromCharCode(c.charCodeAt(0)+32);else o+=c;}return o;}"
        "try{";
    static const char mid[] = "}catch(e){print('@@E:'+__h((e&&e.message)?e.message:e));}"
        "for(var __id in __els){var __st=__els[__id].style;var __o='';for(var __k in __st){if(__st[__k]){if(__o)__o+=';';__o+=__camel(__k)+':'+__st[__k];}}if(__o)print('@@S:'+__h(__id)+':'+__h('s')+':'+__h(__o));}"
        "__fire('DOMContentLoaded');__fire('load');"
        "if(__w.length)print('@@W:'+__h(__w));";
    static char script[16000];
    static char reg[1400];
    dom_registry(reg, (int)sizeof(reg));
    int n = snprintf(script, sizeof(script), "var __REG=[%s];", reg);
    if (n < 0 || n >= (int)sizeof(script)) n = 0;
    int pl = (int)strlen(pre);
    int ml0 = (int)strlen(mid);
    int room = (int)sizeof(script) - n - pl - ml0 - 8;
    if (slen > room) slen = room;
    if (slen < 0) slen = 0;
    memcpy(script + n, pre, (unsigned long)pl); n += pl;
    memcpy(script + n, src, (unsigned long)slen); n += slen;
    script[n++] = 10;
    int ml = ml0;
    memcpy(script + n, mid, (unsigned long)ml); n += ml; script[n] = 0;
    static char out[4096];
    int rc = wjz_user_js_eval(script, out, (int)sizeof(out));
    if (rc < 0) { snprintf(g_jserr, sizeof(g_jserr), "JS_EVAL 调用失败 rc=%d", rc); return; }
    js_parse_output(out, wbuf, wcap, wlen);
}

static int ci_find(const char *h, int n, int from, const char *needle) {
    int nl = (int)strlen(needle);
    for (int i = from; i + nl <= n; i++) if (ci_equal_n(h + i, needle, nl)) return i;
    return -1;
}
static int dom_token_eq(const char *s, int n, const char *t) {
    int l = (int)strlen(t); if (l != n) return 0;
    for (int i = 0; i < n; i++) {
        char a = s[i], b = t[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}
static void dom_escape_text(const char *in, char *out, int cap) {
    int o = 0;
    for (int i = 0; in[i] && o < cap - 8; i++) {
        if (in[i] == '&') { memcpy(out + o, "&amp;", 5); o += 5; }
        else if (in[i] == '<') { memcpy(out + o, "&lt;", 4); o += 4; }
        else if (in[i] == '>') { memcpy(out + o, "&gt;", 4); o += 4; }
        else out[o++] = in[i];
    }
    out[o] = 0;
}
static void dom_apply_set(const char *id, const char *prop, const char *val) {
    int n = g_dom_len;
    char pat1[64], pat2[64];
    snprintf(pat1, sizeof(pat1), "id=\"%s\"", id);
    snprintf(pat2, sizeof(pat2), "id='%s'", id);
    int at = -1, plen = 0;
    for (int i = 0; i < n; i++) {
        if (strncmp(g_dom + i, pat1, strlen(pat1)) == 0) { at = i; plen = (int)strlen(pat1); break; }
        if (strncmp(g_dom + i, pat2, strlen(pat2)) == 0) { at = i; plen = (int)strlen(pat2); break; }
    }
    if (at < 0) return;
    /* 回退到开始标签的 '<'，取标签名 */
    int ts = at;
    while (ts > 0 && g_dom[ts] != '<') ts--;
    if (g_dom[ts] != '<') return;
    int ns = ts + 1;
    while (ns < n && ((g_dom[ns] >= 'a' && g_dom[ns] <= 'z') || (g_dom[ns] >= 'A' && g_dom[ns] <= 'Z') || g_dom[ns] == '-')) ns++;
    char tag[16]; int tn = ns - (ts + 1); if (tn > 15) tn = 15;
    for (int i = 0; i < tn; i++) { char c = g_dom[ts + 1 + i]; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a'); tag[i] = c; }
    tag[tn] = 0;
    int oe = at + plen;
    while (oe < n && g_dom[oe] != '>') oe++;
    if (oe >= n) return;
    int os = oe + 1;
    if (prop[0] == 's') {
        /* 在开始标签 > 前插入 style="..."（若已有 style 则跳过，保持简单） */
        if (ci_find(g_dom, oe, ts, "style=") >= 0) return;
        char esc[360]; dom_escape_text(val, esc, sizeof(esc));
        char add[380]; snprintf(add, sizeof(add), " style=\"%s\"", esc);
        int al = (int)strlen(add);
        if (g_dom_len + al >= (int)sizeof(g_dom) - 1) return;
        for (int q = g_dom_len; q >= oe; q--) g_dom[q + al] = g_dom[q];
        memcpy(g_dom + oe, add, (unsigned long)al);
        g_dom_len += al; g_dom[g_dom_len] = 0;
        return;
    }
    if (prop[0] == 'c') {
        /* 回写 class 属性(setAttribute('class',..)/className): 已有 class="..." 原地改值, 没有则插入 */
        int found = -1, fend = -1;
        for (int k = ts; k + 7 < oe; k++) {
            if (ci_equal_n(g_dom + k, "class=", 6)) {
                char q = g_dom[k + 6];
                if (q == '"' || q == '\'') {
                    int e2 = k + 7; while (e2 < oe && g_dom[e2] != q) e2++;
                    if (e2 < oe) { found = k + 7; fend = e2; }
                    break;
                }
            }
        }
        char esc[160]; dom_escape_text(val, esc, sizeof(esc));
        int vl = (int)strlen(esc);
        if (found >= 0) {
            int old = fend - found;
            int delta = vl - old;
            if (delta > 0 && g_dom_len + delta >= (int)sizeof(g_dom) - 1) return;
            if (delta > 0) { for (int q = g_dom_len; q >= fend; q--) g_dom[q + delta] = g_dom[q]; }
            else if (delta < 0) { for (int q = fend; q <= g_dom_len; q++) g_dom[q + delta] = g_dom[q]; }
            memcpy(g_dom + found, esc, (unsigned long)vl);
            g_dom_len += delta;
            g_dom[g_dom_len] = 0;
        } else {
            char add[200]; snprintf(add, sizeof(add), " class=\"%s\"", esc);
            int al = (int)strlen(add);
            if (g_dom_len + al >= (int)sizeof(g_dom) - 1) return;
            for (int q = g_dom_len; q >= oe; q--) g_dom[q + al] = g_dom[q];
            memcpy(g_dom + oe, add, (unsigned long)al);
            g_dom_len += al; g_dom[g_dom_len] = 0;
        }
        return;
    }
    char close[24]; snprintf(close, sizeof(close), "</%s>", tag);
    int ce = ci_find(g_dom, n, os, close);
    if (ce < 0) return;
    char esc[700];
    const char *ins = val;
    if (prop[0] == 't') { dom_escape_text(val, esc, sizeof(esc)); ins = esc; }
    int il = (int)strlen(ins);
    if (g_dom_len + il >= (int)sizeof(g_dom) - 1) return;
    { int mv = n - ce; if (os + il < ce) { for (int q = 0; q < mv; q++) g_dom[os + il + q] = g_dom[ce + q]; } else { for (int q = mv - 1; q >= 0; q--) g_dom[os + il + q] = g_dom[ce + q]; } }
    memcpy(g_dom + os, ins, (unsigned long)il);
    g_dom_len = n + il - (ce - os);
    g_dom[g_dom_len] = 0;
}

static int run_inline_scripts(const char *h, int n) {
    g_dom_len = 0; g_jslog_len = 0; g_jslog[0] = 0; g_jserr[0] = 0;
    g_nscript = 0; g_njmut = 0;
    int i = 0, last = 0;
    int ext_budget = 6;
    while (i + 8 < n) {
        if (h[i] == '<' && ci_equal_n(h + i + 1, "script", 6) &&
            (h[i + 7] == ' ' || h[i + 7] == '>' || h[i + 7] == '\t' || h[i + 7] == '\r' || h[i + 7] == '\n')) {
            int gt = i + 7; while (gt < n && h[gt] != '>') gt++;
            if (gt >= n) break;
            int cs = gt + 1;
            int ce = ci_find(h, n, cs, "</script>");
            if (ce < 0) break;
            char attr[220], dec[220];
            int has_src = extract_attr(h + i + 1, gt - (i + 1), "src", attr, sizeof(attr));
            /* 复制 script 之前的内容 */
            int keep = i - last;
            if (g_dom_len + keep < (int)sizeof(g_dom) - 1) {
                memcpy(g_dom + g_dom_len, h + last, (unsigned long)keep); g_dom_len += keep;
            }
            char wbuf[4096]; int wlen = 0; wbuf[0] = 0;
            int run_it = 0, sl = 0;
            static char src[10000];
            if (has_src) {
                html_entity_decode(attr, dec, sizeof(dec));
                char u[300]; url_join(g_cur_url, dec, u, sizeof(u));
                if ((strstr(u, "http://") == u || strstr(u, "https://") == u) && ext_budget > 0) {
                    ext_budget--;
                    int jn = 0;
                    if (wjz_user_http_get(u, src, (int)sizeof(src) - 1, &jn, 2500) == 0 && jn > 0) {
                        sl = jn; if (sl > (int)sizeof(src) - 1) sl = (int)sizeof(src) - 1; src[sl] = 0; run_it = 1; g_extscript++;
                    } else {
                        const char *pre = "外链脚本加载失败: "; int o = 0;
                        while (*pre && o < (int)sizeof(g_jserr) - 1) g_jserr[o++] = *pre++;
                        int q = 0; while (dec[q] && o < (int)sizeof(g_jserr) - 1) g_jserr[o++] = dec[q++];
                        g_jserr[o] = 0;
                    }
                } else if (strstr(u, "http://") == u || strstr(u, "https://") == u) {
                    /* 外链脚本预算（最多 6 个）用完：跳过，不算 URL 错误 */
                } else {
                    snprintf(g_jserr, sizeof(g_jserr), "外链脚本不支持该 URL: %.120s", dec);
                }
            } else {
                sl = ce - cs; if (sl > (int)sizeof(src) - 1) sl = (int)sizeof(src) - 1;
                memcpy(src, h + cs, (unsigned long)sl); src[sl] = 0; run_it = 1;
            }
            if (run_it) {
                g_nscript++;
                int need_js = (strstr(src, "document") || strstr(src, "console") || strstr(src, "window") || strstr(src, "print") || strstr(src, "require") || strstr(src, "alert") || strstr(src, "location")) != 0;
                if (need_js) js_run_one(src, sl, wbuf, (int)sizeof(wbuf), &wlen);
                if (wlen > 0 && g_dom_len + wlen < (int)sizeof(g_dom) - 1) {
                    memcpy(g_dom + g_dom_len, wbuf, (unsigned long)wlen); g_dom_len += wlen;
                    g_dom[g_dom_len] = 0;
                }
            }
            i = ce + 9; last = i; continue;
        }
        i++;
    }
    if (last < n && g_dom_len + (n - last) < (int)sizeof(g_dom) - 1) {
        memcpy(g_dom + g_dom_len, h + last, (unsigned long)(n - last)); g_dom_len += n - last;
    }
    g_dom[g_dom_len] = 0;
    for (int k = 0; k < g_njmut; k++) dom_apply_set(g_jmut[k].id, g_jmut[k].prop, g_jmut[k].val);
    return g_dom_len;
}

static void append_js_outputs(void) {
    unsigned char save_sty = g_cur_sty; unsigned int save_col = g_cur_col;
    g_cur_sty = STY_CODE; g_cur_col = 0x0F766Eu;
    if (g_jslog_len > 0 || g_jserr[0]) {
        if (g_txt_len > 0 && g_txt[g_txt_len - 1] != '\n') add_txt('\n');
        add_txt('\n'); add_str("── JS 输出 ──"); add_txt('\n');
        int i = 0;
        while (i < g_jslog_len) {
            int ls = i; while (i < g_jslog_len && g_jslog[i] != '\n') i++;
            char line[256]; int ln = i - ls; if (ln > 240) ln = 240;
            memcpy(line, g_jslog + ls, (unsigned long)ln); line[ln] = 0;
            add_str("log: "); add_str(line); add_txt('\n');
            if (i < g_jslog_len) i++;
        }
        if (g_jserr[0]) {
            g_cur_col = 0xDC2626u; add_str("JS 错误: "); add_str(g_jserr); add_txt('\n');
        }
    }
    g_cur_sty = save_sty; g_cur_col = save_col;
}

/* 状态码 → 横幅文案与颜色 */
static void fill_status_label(void) {
    g_status_label[0] = 0;
    if (g_http_fail) return;
    char buf[80];
    switch (g_status) {
        case 200: snprintf(buf, sizeof(buf), "200 OK"); break;
        case 204: snprintf(buf, sizeof(buf), "204 No Content"); break;
        case 301: case 302: case 303: case 307: case 308:
            snprintf(buf, sizeof(buf), "%d 跳转", g_status); break;
        case 400: snprintf(buf, sizeof(buf), "400 Bad Request"); break;
        case 403: snprintf(buf, sizeof(buf), "403 Forbidden"); break;
        case 404: snprintf(buf, sizeof(buf), "404 Not Found"); break;
        case 500: snprintf(buf, sizeof(buf), "500 Internal Server Error"); break;
        case 502: snprintf(buf, sizeof(buf), "502 Bad Gateway"); break;
        case 503: snprintf(buf, sizeof(buf), "503 Service Unavailable"); break;
        default:
            if (g_status <= 0) snprintf(buf, sizeof(buf), "无响应");
            else if (g_status >= 400) snprintf(buf, sizeof(buf), "%d 服务器错误", g_status);
            else snprintf(buf, sizeof(buf), "%d", g_status);
            break;
    }
    if (g_redirect > 0)
        snprintf(g_status_label, sizeof(g_status_label), "HTTP %d 跳转（已跟随）→ HTTP %s",
                 g_redirect, buf);
    else
        snprintf(g_status_label, sizeof(g_status_label), "HTTP %s", buf);
    if (g_is_tls)
        snprintf(g_status_label + strlen(g_status_label),
                 sizeof(g_status_label) - strlen(g_status_label),
                 g_page_tls_ver == 0x0304 ? "  ·  HTTPS: TLS1.3 证书链已校验" : "  ·  HTTPS: TLS1.2 证书链已校验");
}

static unsigned status_color(void) {
    if (g_http_fail) return 0xDC2626u;
    if (g_status >= 500) return 0xDC2626u;
    if (g_status >= 400) return 0xDC2626u;
    if (g_status >= 300) return 0xD97706u;
    return 0x16A34Au;
}

static void show_error(const char *msg) {
    g_http_fail = 1;
    g_home = 0;
    g_nlines = 0;
    snprintf(g_status_msg, sizeof(g_status_msg), "%s", msg);
    g_dirty = 1;
}

#include "browser_gfx.c"

static void load_url(const char *url) {
    char full[MAX_URL];
    snprintf(full, sizeof(full), "%s", url);
    g_cur_url[0] = 0;
    g_loading = 1;
    g_http_fail = 0;
    g_home = 0;
    g_scroll = 0;
    g_nlines = 0;
    g_nlinks = 0;
    g_editing = 0;
    g_is_tls = strncmp(full, "https://", 8) == 0;
    g_status = 0; g_redirect = 0; g_fail[0] = 0;
    snprintf(g_status_msg, sizeof(g_status_msg), "正在加载 %s", full);
    g_dirty = 1;
    draw();
    g_dirty = 0;
    wjz_gui_client_flush();

    int out_len = 0;
    int rc = wjz_user_http_get(full, g_raw, RAW_CAP - 1, &out_len, 6000);
    g_page_tls_ver = wjz_user_tls_version();
    g_loading = 0;
    g_status = wjz_http_last_info(g_fail, sizeof(g_fail), &g_redirect);

    /* 204 ??????????rc==0 ????? 204 ?????? */
    if (rc != 0 || (out_len <= 0 && g_status != 204)) {
        if (!wjz_net_ready()) show_error("网卡未就绪：网络不可用");
        else if (g_fail[0]) show_error(g_fail);
        else if (g_is_tls) show_error("HTTPS 连接失败（TLS 握手或协商未通过）");
        else show_error("域名解析 / 连接失败（DNS 或超时）");
        fill_status_label();
        return;
    }
    if (out_len > RAW_CAP - 1) out_len = RAW_CAP - 1;
    g_raw[out_len] = 0;
    strncpy(g_cur_url, full, MAX_URL - 1);
    g_cur_url[MAX_URL - 1] = 0;
    strncpy(g_url, full, MAX_URL - 1);
    g_url[MAX_URL - 1] = 0;
    g_url_len = (int)strlen(g_url);
    g_clear_on_type = 1;
    g_extcss[0] = 0; g_nlinkcss = 0; g_extscript = 0;
    g_gfx_on = 0;
    /* 图形化模式判定：内联 <style> 总量 ≥ 4KB 的“重样式”页面走图形化引擎；否则保持文本管线 */
    int gfx_cand = gfx_css_hint_bytes(g_raw, out_len) >= 4096;
    int dom_len = 0;
    if (gfx_cand) {
        dom_len = out_len;
        if (dom_len > (int)sizeof(g_dom) - 1) dom_len = (int)sizeof(g_dom) - 1;
        memcpy(g_dom, g_raw, (unsigned long)dom_len);
        g_dom[dom_len] = 0;
        g_dom_len = dom_len;
    } else {
        dom_len = run_inline_scripts(g_raw, out_len);
        load_external_css();
        html_to_text(g_dom, dom_len);
        append_js_outputs();
        reflow(W - 64);
        fetch_img_dims();
    }
    if (gfx_cand) {
        if (!gfx_try_build()) {
            /* 规则不足等：回退文本排版管线（g_raw 未被图形化路径改写） */
            dom_len = run_inline_scripts(g_raw, out_len);
            load_external_css();
            html_to_text(g_dom, dom_len);
            append_js_outputs();
            reflow(W - 64);
            fetch_img_dims();
        }
    }
    fill_status_label();
    if (g_status == 204 && out_len <= 0)
        snprintf(g_status_msg, sizeof(g_status_msg), "%s · 服务器未返回正文（204）", g_status_label);
    else if (g_gfx_on)
        snprintf(g_status_msg, sizeof(g_status_msg), "%s · 图形化 %d字节 规则%d 节点%d 图%d(%d,%dx%d,%04x) 链%d",
                 g_status_label, out_len, g_ngrule, g_gn_nodes, g_ngimg,
                 g_ngimg > 0 ? (int)g_gimgok[0] : -1,
                 g_ngimg > 0 ? (int)g_gimgw[0] : 0, g_ngimg > 0 ? (int)g_gimgh[0] : 0,
                 g_ngimg > 0 ? (unsigned)g_gimgpx[0][ (g_gimgw[0]*g_gimgh[0])/2 ] : 0u, g_nglink);
    else
        snprintf(g_status_msg, sizeof(g_status_msg), "%s · 已加载 %d 字节 · %d 行 · 链接 %d 个 · 脚本 %d 个",
                 g_status_label, out_len, g_nlines, g_nlinks, g_nscript + g_extscript);
    g_dirty = 1;
}

static void navigate(const char *url, int push) {
    char full[MAX_URL];
    normalize_url(url, full, sizeof(full));
    if (!full[0]) return;
    if (push) {
        g_hist_len = g_hist_cur + 1;
        if (g_hist_len < HIST_CAP) {
            strncpy(g_hist[g_hist_len], full, MAX_URL - 1);
            g_hist[g_hist_len][MAX_URL - 1] = 0;
            g_hist_len++;
        }
        g_hist_cur = g_hist_len - 1;
    }
    load_url(full);
}

static void go_home(void) {
    g_home = 1;
    g_http_fail = 0;
    g_loading = 0;
    g_nlines = 0;
    g_nlinks = 0;
    g_scroll = 0;
    g_cur_url[0] = 0;
    g_editing = 0;
    g_status = 0; g_redirect = 0; g_fail[0] = 0; g_status_label[0] = 0;
    strncpy(g_home_link_href, "http://10.0.2.2:8000/", sizeof(g_home_link_href) - 1);
    g_home_link_href[sizeof(g_home_link_href) - 1] = 0;
    g_home_link[0] = g_home_link[1] = g_home_link[2] = g_home_link[3] = 0;
    snprintf(g_status_msg, sizeof(g_status_msg), "主页");
    g_dirty = 1;
}

/* ── 绘制 ────────────────────────────────────────────────── */
static void draw_toolbar(void) {
    wjz_ui_fill(0, 0, W, TOP, 0xFFFFFFu);
    wjz_ui_fill(0, TOP - 1, W, 1, 0xD6DCE6u);
    wjz_ui_text(16, 14, "浏览器", 1, 0x111827u, 0xFFFFFFu);

    struct { int x; const char *label; } btns[] = {
        { 76, "←" }, { 120, "→" }, { 164, "R" }, { 208, "H" },
    };
    for (int i = 0; i < 4; i++) {
        wjz_ui_rrect_fill(btns[i].x, ADDR_Y, 38, ADDR_H, 9, 0xEEF2F9u);
        int tw = wjz_ui_text_w(btns[i].label, 1);
        wjz_ui_text(btns[i].x + (38 - tw) / 2, ADDR_Y + 10, btns[i].label, 1, 0x334155u, 0xEEF2F9u);
    }

    wjz_ui_rrect_fill(256, ADDR_Y, W - 256 - 76, ADDR_H, 9, g_editing ? 0x4F7CF7u : 0xD7DEEAu);
    wjz_ui_rrect_fill(258, ADDR_Y + 2, W - 260 - 76, ADDR_H - 4, 7, 0xFFFFFFu);
    if (g_url_len > 0) {
        char shown[MAX_URL];
        snprintf(shown, sizeof(shown), "%s", g_url);
        wjz_ui_text(274, ADDR_Y + 11, shown, 1, 0x1E293Bu, 0xFFFFFFu);
        if (g_editing) {
            int tw = wjz_ui_text_w(g_url, 1);
            wjz_ui_fill(274 + (tw > 0 ? tw + 2 : 0), ADDR_Y + 9, 2, 18, 0x1E293Bu);
        }
    } else if (g_editing) {
        wjz_ui_text(274, ADDR_Y + 11, "输入网址，例如 example.com 后按 Enter", 1, 0x94A3B8u, 0xFFFFFFu);
        wjz_ui_fill(274, ADDR_Y + 9, 2, 18, 0x1E293Bu);
    } else {
        wjz_ui_text(274, ADDR_Y + 11, g_cur_url[0] ? g_cur_url : "about:home", 1, 0x1E293Bu, 0xFFFFFFu);
    }

    wjz_ui_text_tr(986, 10, "X", 2, 0x64748Bu);
}

static void draw_page(void) {
    wjz_ui_fill(0, PAGE_Y, W, H - PAGE_Y - 32, 0xFFFFFFu);
    if (g_home) {
        const char *h1 = "WJZOS 浏览器主页";
        const char *h2 = "在地址栏输入网址后按 Enter 打开网页";
        const char *h3 = "← 后退   → 前进   R 刷新   页面内蓝色链接可点击跳转";
        int tw = wjz_ui_text_w(h1, 2);
        wjz_ui_text((W - tw) / 2, 260, h1, 2, 0x334155u, 0xFFFFFFu);
        tw = wjz_ui_text_w(h2, 1);
        wjz_ui_text((W - tw) / 2, 316, h2, 1, 0x94A3B8u, 0xFFFFFFu);
        tw = wjz_ui_text_w(h3, 1);
        wjz_ui_text((W - tw) / 2, 356, h3, 1, 0x64748Bu, 0xFFFFFFu);
        const char *lk = "打开本地测试页：10.0.2.2:8000/";
        int lw = wjz_ui_text_w(lk, 1);
        int lx = (W - lw) / 2, ly = 404;
        wjz_ui_text(lx, ly, lk, 1, 0x2563EBu, 0xFFFFFFu);
        g_home_link[0] = lx - 4; g_home_link[1] = ly - 4;
        g_home_link[2] = lw + 8; g_home_link[3] = 24;
        return;
    }
    if (g_loading) {
        const char *s = "正在加载…";
        int tw = wjz_ui_text_w(s, 2);
        wjz_ui_text((W - tw) / 2, 300, s, 2, 0x475569u, 0xFFFFFFu);
        return;
    }
    if (g_http_fail) {
        const char *s = "网页打不开";
        int tw = wjz_ui_text_w(s, 2);
        wjz_ui_text((W - tw) / 2, 280, s, 2, 0xDC2626u, 0xFFFFFFu);
        tw = wjz_ui_text_w(g_status_msg, 1);
        wjz_ui_text((W - tw) / 2, 334, g_status_msg, 1, 0x64748Bu, 0xFFFFFFu);
        return;
    }

    /* 状态横幅：区分 2xx/3xx/4xx/5xx 与网络错误 */
    if (g_status_label[0]) {
        wjz_ui_text(32, BANNER_Y, g_status_label, 1, status_color(), 0xFFFFFFu);
    }

    if (g_gfx_on) {
        gfx_paint();
        return;
    }

    if (g_nlines == 0) {
        const char *h1 = (g_status == 204) ? "HTTP 204：服务器没有返回正文"
                                            : "输入网址后按 Enter 打开网页";
        int tw = wjz_ui_text_w(h1, 2);
        wjz_ui_text((W - tw) / 2, 300, h1, 2, 0x334155u, 0xFFFFFFu);
        return;
    }

    char linebuf[512];
    int y = BODY_Y;
    for (int r = 0; r < MAX_VISIBLE; r++) {
        int li = g_scroll + r;
        if (li >= g_nlines) break;
        /* ?????: ? PNG ???? 2? ????????? 200?72 */
        if (g_line_img[li] >= 0) {
            ImgRef *im = g_line_img[li] < g_nimg ? &g_img[g_line_img[li]] : 0;
            int bw = 200, bh = 72;
            if (im && im->w > 0) {
                bw = im->w * 2; if (bw > 360) bw = 360; if (bw < 80) bw = 80;
                bh = im->h * 2; if (bh > 160) bh = 160; if (bh < 48) bh = 48;
            }
            if (y + bh > H - 48) break;
            wjz_ui_rrect_fill(32, y, bw, bh, 8, 0xF1F5F9u);
            wjz_ui_fill(32, y, bw, 1, 0xCBD5E1u);
            wjz_ui_fill(32, y + bh - 1, bw, 1, 0xCBD5E1u);
            wjz_ui_fill(32, y, 1, bh, 0xCBD5E1u);
            wjz_ui_fill(32 + bw - 1, y, 1, bh, 0xCBD5E1u);
            if (im && g_line_img[li] < 8 && g_haspx[g_line_img[li]]) {
                int pk = g_line_img[li], sz = 6;
                for (int cy = 0; cy < IMGH; cy++)
                    for (int cx = 0; cx < IMGW; cx++) {
                        unsigned char *p = &g_imgpx[pk][(cy * IMGW + cx) * 3];
                        unsigned int c = ((unsigned)p[0] << 16) | ((unsigned)p[1] << 8) | p[2];
                        if (c) wjz_ui_fill(36 + cx * sz, y + 6 + cy * sz, sz, sz, c);
                    }
                y += bh + 12;
                continue;
            }
            char lab[96];
            if (im && im->w > 0)
                snprintf(lab, sizeof(lab), "图片 %d×%d%s%s", im->w, im->h, im->alt[0] ? "：" : "", im->alt);
            else
                snprintf(lab, sizeof(lab), "图片%s%s", (im && im->alt[0]) ? "：" : "", im ? im->alt : "");
            int lw = wjz_ui_text_w(lab, 1);
            int lx = 32 + (bw - lw) / 2;
            if (lx < 40) lx = 40;
            wjz_ui_text(lx, y + bh / 2 - 8, lab, 1, 0x64748Bu, 0xF1F5F9u);
            y += bh + 12;
            continue;
        }
        /* ????? */
        if (g_line_hr[li]) {
            wjz_ui_fill(32, y + 10, W - 78, 1, 0xCBD5E1u);
            y += 18;
            continue;
        }
        int len = g_lines[li].len;
        int bi = 0;
        int skip_id = 0;
        for (int k = 0; k < len && bi < (int)sizeof(linebuf) - 1; k++) {
            char ch = g_txt[g_lines[li].off + k];
            if (ch == MK_LINK_START) { skip_id = 1; continue; }
            if (skip_id) { skip_id = 0; continue; }
            if (ch == MK_LINK_END) continue;
            if (ch == MK_IMG || ch == MK_HR) continue;
            linebuf[bi++] = ch;
        }
        linebuf[bi] = 0;
        unsigned char st = g_line_sty[li];
        int scale = (st & STY_BIG) ? 2 : 1;
        unsigned fg;
        if (g_line_link[li] >= 0) fg = 0x2563EBu;
        else if (g_line_col[li]) fg = g_line_col[li];
        else if (st & STY_CODE) fg = 0x0F766Eu;
        else if (st & STY_BOLD) fg = 0x0B1220u;
        else fg = 0x1E293Bu;
        int padx = (int)g_line_pad[li];
        if (padx > 24) padx = 24;
        unsigned int lbg = g_line_bg[li], lbrd = g_line_brd[li];
        if (lbg) wjz_ui_fill(24 + padx, y - 1, W - 72 - padx, LINE_H, lbg);
        if (lbrd) {
            wjz_ui_fill(24 + padx, y - 1, W - 72 - padx, 1, lbrd);
            wjz_ui_fill(24 + padx, y + LINE_H - 2, W - 72 - padx, 1, lbrd);
            wjz_ui_fill(24 + padx, y - 1, 1, LINE_H, lbrd);
            wjz_ui_fill(W - 49, y - 1, 1, LINE_H, lbrd);
        }
        if (st & STY_CODE) wjz_ui_fill(24, y - 1, W - 72, LINE_H, 0xF8FAFCu);
        int tx = 32 + padx;
        if (st & STY_CENTER) {
            int tw = wjz_ui_text_w(linebuf, scale);
            tx = (W - tw) / 2;
            if (tx < 16) tx = 16;
        }
        if (y + LINE_H > H - 40) break;
        unsigned int tb = lbg ? lbg : ((st & STY_CODE) ? 0xF8FAFCu : 0xFFFFFFu);
        wjz_ui_text(tx, y, linebuf, scale, fg, tb);
        if (st & STY_ITAL) wjz_ui_text(tx + 1, y, linebuf, scale, fg, tb);
        if (st & STY_UND) {
            int tw = wjz_ui_text_w(linebuf, scale);
            wjz_ui_fill(tx, y + (scale == 2 ? 30 : 15), tw, 1, fg);
        }
        y += (scale == 2) ? LINE_H + 12 : LINE_H;
    }
    if (g_nlines > MAX_VISIBLE) {
        int track_h = H - BODY_Y - 32 - 20;
        int bar_h = track_h * MAX_VISIBLE / g_nlines;
        if (bar_h < 30) bar_h = 30;
        int bar_y = BODY_Y + 10 + (track_h - bar_h) * g_scroll / (g_nlines - MAX_VISIBLE);
        wjz_ui_rrect_fill(W - 14, BODY_Y + 10, 5, track_h, 2, 0xE2E8F0u);
        wjz_ui_rrect_fill(W - 14, bar_y, 5, bar_h, 2, 0x94A3B8u);
    }
}

static void draw(void) {
    wjz_ui_fill(0, 0, W, H, 0xF4F6FAu);
    draw_toolbar();
    draw_page();
    wjz_ui_fill(0, H - 32, W, 32, 0xFFFFFFu);
    wjz_ui_fill(0, H - 32, W, 1, 0xDDE3EDu);
    const char *hint = "Enter 打开   ←/→ 历史   链接可点";
    int hw = wjz_ui_text_w(hint, 1);
    wjz_ui_text_tr(W - hw - 20, H - 24, hint, 1, 0x94A3B8u);
    /* ????????????????????????HTTPS ????? */
    const char *sl = g_status_msg[0] ? g_status_msg : "就绪";
    char stbuf[160];
    int maxc = (W - 20 - hw - 28) / 8;
    if (maxc > (int)sizeof(stbuf) - 4) maxc = (int)sizeof(stbuf) - 4;
    int sn = (int)strlen(sl);
    if (sn > maxc) {
        sn = maxc;
        while (sn > 0 && ((unsigned char)sl[sn] & 0xC0) == 0x80) sn--;
        memcpy(stbuf, sl, (unsigned long)sn);
        stbuf[sn] = 0;
        strcpy(stbuf + sn, "…");
    } else {
        strcpy(stbuf, sl);
    }
    wjz_ui_text_tr(20, H - 24, stbuf, 1, 0x64748Bu);
}

/* ── 交互 ───────────────────────────────────────────────── */
static void refresh_current(void) {
    if (g_cur_url[0]) load_url(g_cur_url);
}

static void go_back(void) {
    if (g_hist_cur > 0) {
        g_hist_cur--;
        load_url(g_hist[g_hist_cur]);
    }
}
static void go_forward(void) {
    if (g_hist_cur < g_hist_len - 1) {
        g_hist_cur++;
        load_url(g_hist[g_hist_cur]);
    }
}

static void addr_backspace(void) {
    if (g_clear_on_type) {
        g_url_len = 0; g_url[0] = 0; g_clear_on_type = 0;
    } else if (g_url_len > 0) {
        g_url_len--;
        while (g_url_len > 0 && ((unsigned char)g_url[g_url_len] & 0xC0) == 0x80) g_url_len--;
        g_url[g_url_len] = 0;
    }
    g_dirty = 1;
}

static void addr_append(const char *s, int n) {
    if (g_clear_on_type) { g_url_len = 0; g_url[0] = 0; g_clear_on_type = 0; }
    for (int k = 0; k < n && g_url_len < MAX_URL - 1; k++) {
        g_url[g_url_len++] = s[k];
        g_url[g_url_len] = 0;
    }
    g_dirty = 1;
}

static void handle_key(int ch) {
    if (g_editing) {
        if (ch == '\r' || ch == '\n') { navigate(g_url, 1); return; }
        if (ch == 8 || ch == 127) { addr_backspace(); return; }
        if (ch >= 32 && ch < 127) {
            char c = (char)ch;
            addr_append(&c, 1);
            return;
        }
    }
    if (ch == 0x83 || ch == 'k' || ch == 'K') { if (g_scroll > 0) { g_scroll--; g_dirty = 1; } return; }
    if (ch == 0x84 || ch == 'j' || ch == 'J') {
        if (g_scroll + MAX_VISIBLE < g_nlines) { g_scroll++; g_dirty = 1; }
        return;
    }
    if (ch == 27) { g_editing = 0; g_dirty = 1; }
}

/* EV_COMMIT：整串 UTF-8 文本投递；text_len==0 时 ch 为控制码 */
static void handle_commit(const char *text, int tlen, int ctrl) {
    if (ctrl == 0x0D) { navigate(g_url, 1); return; }
    if (ctrl == 0x08) { addr_backspace(); return; }
    if (g_editing && text && tlen > 0) addr_append(text, tlen);
}

static int in_button(int x, int y, int bx, int bw) {
    return y >= ADDR_Y && y <= ADDR_Y + ADDR_H && x >= bx && x <= bx + bw;
}

static void handle_mouse(int x, int y, int buttons, int prev, int wheel) {
    if ((buttons & 1) != 0 && (prev & 1) == 0) {
        int li = (y - BODY_Y) / LINE_H;
        if (y < TOP) {
            if (x >= 960) { wjz_user_exit(0); return; }
            if (in_button(x, y, 76, 38)) { go_back(); return; }
            if (in_button(x, y, 120, 38)) { go_forward(); return; }
            if (in_button(x, y, 164, 38)) { refresh_current(); return; }
            if (in_button(x, y, 208, 38)) { go_home(); return; }
            if (x >= 256) { g_editing = 1; g_clear_on_type = 1; g_dirty = 1; return; }
            return;
        }
        if (g_home) {
            if (x >= g_home_link[0] && x <= g_home_link[0] + g_home_link[2] &&
                y >= g_home_link[1] && y <= g_home_link[1] + g_home_link[3]) {
                navigate(g_home_link_href, 1);
                return;
            }
            g_editing = 0;
            return;
        }
        if (g_gfx_on) {
            g_editing = 0;
            const char *gh = gfx_click_at(x, y);
            if (gh && gh[0]) {
                char target[MAX_URL];
                url_join(g_cur_url, gh, target, sizeof(target));
                navigate(target, 1);
                return;
            }
            g_dirty = 1;
            return;
        }
        int lid = -1;
        if (!g_home && !g_http_fail && g_nlines > 0 && li >= 0 && li < g_nlines) {
            lid = g_line_link[li];
        }
        if (lid >= 0 && lid < g_nlinks && g_link_href[lid][0]) {
            char target[MAX_URL];
            url_join(g_cur_url, g_link_href[lid], target, sizeof(target));
            navigate(target, 1);
            return;
        }
        g_editing = 0;
        g_dirty = 1;
        return;
    }
    if (wheel != 0) {
        if (wheel > 0) { if (g_scroll > 0) g_scroll--; }
        else { if (g_scroll + MAX_VISIBLE < g_nlines) g_scroll++; }
        g_dirty = 1;
    }
}

int wjz_c_main(void) {
    const char *arg = wjz_gui_client_arg();
    if (arg && arg[0]) {
        snprintf(g_url, sizeof(g_url), "%s", arg);
        g_url_len = strlen(g_url);
        g_editing = 0;
        g_clear_on_type = 1;
        navigate(arg, 1);
    } else {
        go_home();
    }
    for (;;) {
        if (g_dirty) {
            draw();
            g_dirty = 0;
        }
        wjz_gui_client_flush();
        wjz_gui_event_t ev;
        int rc = wjz_user_wait_event(&ev);
        if (rc < 0) break;
        if (ev.type == WJZ_GUI_EV_KEY) {
            handle_key(ev.ch);
        } else if (ev.type == WJZ_GUI_EV_MOUSE) {
            handle_mouse(ev.x, ev.y, ev.buttons, ev.prev_buttons, ev.wheel);
        } else if (ev.type == WJZ_GUI_EV_COMMIT) {
            handle_commit(ev.text, ev.text_len, ev.ch);
        }
    }
    wjz_user_exit(0);
    return 0;
}
