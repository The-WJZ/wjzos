/* browser_gfx.c —— v7 图形化渲染引擎（CSS 级联 + 简化盒模型/流式/flex/定位布局 + 绘图层）
 * 由 browser_app.c 内联 #include，与主程序共用同一编译单元。
 *
 * 触发条件：页面自带足量 CSS（内联 <style> 或外链样式表 ≥ 4KB，且解析出 ≥ 25 条规则）时走本引擎；
 * 否则仍走既有文本排版管线（老测试页 /v4 /v6 /styled /script /complex 等保持原行为）。
 *
 * 真实资源：样式表与图片全部经 wjz_user_http_get（内核 TLS1.3 / HTTP2 管线）下载；
 * 图片由 img_decode.c 真实解码（PNG inflate / JPEG baseline / BMP）为 RGB565，再由显示列表
 * WJZ_GUI_OP_IMG 交给内核合成服务缩放绘制。
 *
 * 如实边界（不支持）：不执行 JS 产生的 DOM 变更、无 CSS grid/float/伪元素/伪类状态/box-shadow、
 * 无 overflow 裁剪与圆角裁剪、无滚动；字号只有 1x(16px)/2x(32px) 两档且无粗体字重；
 * SVG 矢量路径不解析（只保留占位盒，搜索/麦克风图标用几何图形近似绘制）。
 */

#include "img_decode.h"

#define GFX_VY        (BODY_Y)              /* 页面可视区顶部（横幅下方） */
#define GFX_VH        (H - 32 - BODY_Y)     /* 页面可视区高度 */

#define GFX_MAX_NODES 1400
#define GFX_TAG_LEN   12
#define GFX_CLS_LEN   64
#define GFX_ID_LEN    24
#define GFX_TEXT_CAP  49152
#define GFX_MAX_RULES 1500
#define GFX_SEL_MAX   72
#define GFX_CSS_CAP   102400
#define GFX_MAX_VARS  80
#define GFX_VAR_NL    24
#define GFX_VAR_VL    88
#define GFX_BGI_MAX   16
#define GFX_BGI_URL   200
#define GFX_IMG_MAX   10
#define GFX_IMG_PIX   26000
#define GFX_BOX_MAX   1500
#define GFX_LINK_MAX  48
#define GFX_HREF_LEN  140

/* 长度值编码：GV_UNSET=未设置；>=GV_PCT 为百分比*10（如 20% → 1000200） */
#define GV_UNSET (-1000000)
#define GV_PCT   1000000

typedef struct {
    int parent, first, last, next;
    int toff, tlen;          /* 文本节点: g_gtext 片段 */
    int aoff, alen;          /* 元素节点: 开始标签属性区（g_dom 偏移），文本节点 aoff=-1 */
    int elem;
} GNode;

typedef struct {
    unsigned bg, bg2, fg, brd;
    int w, h, left, top, right, bottom, maxw, fs, z;
    short pt, pr, pb, pl;
    short mt, mr, mb, ml;
    short rad, bw;
    short minh, maxh;
    unsigned char has_bg, has_grad, has_fg, has_brd;
    unsigned char bg_a, brd_a;
    unsigned char disp, pos, fdir, just, align;
    unsigned char bgi;        /* g_gbgi 索引+1, 0=无 */
    unsigned char wset, hset, lset, tset, rset, bset, mwset;
    unsigned char bold, has_bold, align_txt, hidden, nowrap, grow, ovf, gap;
} GS;

typedef struct { char sel[GFX_SEL_MAX]; unsigned short spec; GS st; } GRule;

typedef struct {
    short x, y, w, h;
    short rad;
    unsigned bg, bg2, fg, brd;
    short z;
    int toff, tlen;
    short img, bgimg, link;
    unsigned char has_bg, has_grad, has_brd, bg_a, brd_a, bw, kind, fs, align_txt, icon, pos, bgi;
} GBox;

/* kind: 0 盒(背景/边框) 1 文本 2 图片 3 图标 */

static GNode g_gn[GFX_MAX_NODES];
static char  g_gtag[GFX_MAX_NODES][GFX_TAG_LEN];
static char  g_gcls[GFX_MAX_NODES][GFX_CLS_LEN];
static char  g_gid[GFX_MAX_NODES][GFX_ID_LEN];
static int   g_gn_nodes, g_gn_root;
static char  g_gtext[GFX_TEXT_CAP];
static int   g_gtext_len;

static GS    g_gnst[GFX_MAX_NODES];
static GRule g_grule[GFX_MAX_RULES];
static int   g_ngrule;
static char  g_gcss[GFX_CSS_CAP];
static int   g_gcss_len;
static char  g_gvar_n[GFX_MAX_VARS][GFX_VAR_NL];
static char  g_gvar_v[GFX_MAX_VARS][GFX_VAR_VL];
static int   g_gvar_cnt;
static char  g_gbgi[GFX_BGI_MAX][GFX_BGI_URL];
static int   g_gbgi_n;
static char  g_gbgi_used[GFX_BGI_MAX];

static GBox  g_gbox[GFX_BOX_MAX];
static int   g_ngbox;
static char  g_glink_href[GFX_LINK_MAX][GFX_HREF_LEN];
static int   g_nglink;

static unsigned short g_gimgpx[GFX_IMG_MAX][GFX_IMG_PIX];
static short g_gimgw[GFX_IMG_MAX], g_gimgh[GFX_IMG_MAX];
static unsigned char g_gimgok[GFX_IMG_MAX];
static int   g_ngimg;

/* 元素节点 → 已解码 <img> 资源槽 与固有尺寸 */
static short g_gnimg[GFX_MAX_NODES], g_gnimw[GFX_MAX_NODES], g_gnimh[GFX_MAX_NODES];
/* 元素布局后的边框盒（供 absolute 子元素定位参照） */
static short g_nbx[GFX_MAX_NODES], g_nby[GFX_MAX_NODES], g_nbw[GFX_MAX_NODES], g_nbh[GFX_MAX_NODES];
static unsigned char g_nlaid[GFX_MAX_NODES];

static int g_gfx_on;
static char  g_gcss_http[65536];
static int   g_glay_link = -1;
static int g_glay_err;

/* ── 属性读取（带 token 边界检查，值原样返回） ───────────────── */
static int gfx_attr_raw(int off, int len, const char *name, char *out, int cap) {
    const char *s = g_dom + off;
    int i = 0, nl = (int)strlen(name);
    if (cap > 0) out[0] = 0;
    while (i < len) {
        while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '/')) i++;
        if (i >= len) break;
        int ns = i;
        while (i < len && s[i] != '=' && s[i] != ' ' && s[i] != '\t' && s[i] != '\n' && s[i] != '\r' && s[i] != '>') i++;
        int ne = i;
        int j = i;
        while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
        if (j < len && s[j] == '=') {
            j++;
            while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
            char q = 0;
            if (j < len && (s[j] == '"' || s[j] == '\'')) { q = s[j]; j++; }
            int vs = j;
            if (q) { while (j < len && s[j] != q) j++; }
            else { while (j < len && s[j] != ' ' && s[j] != '\t' && s[j] != '\n' && s[j] != '\r' && s[j] != '>') j++; }
            int ve = j;
            if (q && j < len) j++;
            if (ne - ns == nl && ci_equal_n(s + ns, name, nl)) {
                int vn = ve - vs;
                if (vn > cap - 1) vn = cap - 1;
                memcpy(out, s + vs, (unsigned long)vn);
                out[vn] = 0;
                return 1;
            }
            i = j;
        } else {
            if (ne == ns) { i++; continue; }
            if (ne - ns == nl && ci_equal_n(s + ns, name, nl)) { out[0] = 0; return 1; }
        }
    }
    return 0;
}

/* ── 小工具 ─────────────────────────────────────────────── */
static int gfx_ci_has(const char *v, int vlen, const char *pat) {
    int pl = (int)strlen(pat);
    for (int i = 0; i + pl <= vlen; i++) if (ci_equal_n(v + i, pat, pl)) return 1;
    return 0;
}
static int gfx_ci_eq(const char *v, int vlen, const char *pat) {
    int pl = (int)strlen(pat);
    while (vlen > 0 && (*v == ' ' || *v == '\t')) { v++; vlen--; }
    while (vlen > 0 && (v[vlen - 1] == ' ' || v[vlen - 1] == '\t')) vlen--;
    return vlen == pl && ci_equal_n(v, pat, pl);
}
static int gfx_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* 解析颜色（含 alpha）：成功返回 1 */
static int gfx_color(const char *v, int vlen, unsigned *rgb, int *alpha) {
    int i = 0;
    while (i < vlen && (v[i] == ' ' || v[i] == '\t')) i++;
    *rgb = 0; *alpha = 255;
    if (i >= vlen) return 0;
    if (v[i] == '#') {
        int h[8], n = 0;
        i++;
        while (i < vlen && n < 8 && gfx_hex(v[i]) >= 0) { h[n++] = gfx_hex(v[i]); i++; }
        if (n == 3 || n == 4) {
            *rgb = (unsigned)((((h[0] << 4) | h[0]) << 16) | (((h[1] << 4) | h[1]) << 8) | ((h[2] << 4) | h[2]));
            if (n == 4) *alpha = (h[3] << 4) | h[3];
            return 1;
        }
        if (n >= 6) {
            *rgb = (unsigned)((((h[0] << 4) | h[1]) << 16) | (((h[2] << 4) | h[3]) << 8) | ((h[4] << 4) | h[5]));
            if (n >= 8) *alpha = (h[6] << 4) | h[7];
            return 1;
        }
        return 0;
    }
    if ((v[i] == 'r' || v[i] == 'R') && i + 3 < vlen && ci_equal_n(v + i, "rgb", 3)) {
        int j = i + 3;
        int isa = 0;
        if (j < vlen && v[j] == 'a') { isa = 1; j++; }
        if (j >= vlen || v[j] != '(') return 0;
        j++;
        int part[4] = {0, 0, 0, 255}, pi = 0, got = 0;
        while (j < vlen && v[j] != ')' && pi < 4) {
            while (j < vlen && (v[j] == ' ' || v[j] == ',' || v[j] == '/')) j++;
            if (j >= vlen || v[j] == ')') break;
            if (pi == 3) {
                /* alpha: 小数或百分数（0..1 或 0%..100%） */
                int ip = 0, fp = 0, fd = 1, pct = 0;
                while (j < vlen && v[j] >= '0' && v[j] <= '9') { ip = ip * 10 + (v[j] - '0'); j++; }
                if (j < vlen && v[j] == '.') {
                    j++;
                    while (j < vlen && v[j] >= '0' && v[j] <= '9') { if (fd < 1000) { fp = fp * 10 + (v[j] - '0'); fd *= 10; } j++; }
                }
                if (j < vlen && v[j] == '%') { pct = 1; j++; }
                int a;
                if (pct) a = ip * 255 / 100;
                else a = ip * 255 + (fp * 255) / fd;
                if (a < 0) a = 0;
                if (a > 255) a = 255;
                part[3] = a; got = 4;
                while (j < vlen && v[j] != ')') j++;
                break;
            }
            int num = 0, any = 0;
            while (j < vlen && v[j] >= '0' && v[j] <= '9') { num = num * 10 + (v[j] - '0'); j++; any = 1; }
            if (j < vlen && v[j] == '%') {
                int pct = num; j++;
                num = pct * 255 / 100;
                while (j < vlen && v[j] >= '0' && v[j] <= '9') j++;
            }
            if (any) { part[pi++] = num; got = pi; }
            else j++;
        }
        if (pi >= 3) {
            int r = part[0], g = part[1], b = part[2];
            if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
            *rgb = ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
            *alpha = part[3];
            return 1;
        }
        return 0;
    }
    struct { const char *n; unsigned c; } names[] = {
        {"transparent",0xFFFFFF},{"black",0x000000},{"white",0xFFFFFF},{"gray",0x808080},{"grey",0x808080},
        {"silver",0xC0C0C0},{"red",0xFF0000},{"green",0x008000},{"blue",0x0000FF},{"yellow",0xFFFF00},
        {"orange",0xFFA500},{"purple",0x800080},{"pink",0xFFC0CB},{"cyan",0x00FFFF},{"magenta",0xFF00FF},
        {"brown",0xA52A2A},{"navy",0x000080},{"teal",0x008080},{"lime",0x00FF00},{"olive",0x808000},
        {"maroon",0x800000},{"aqua",0x00FFFF},{"fuchsia",0xFF00FF},{"lightgray",0xD3D3D3},{"darkgray",0xA9A9A9},
        {"whitesmoke",0xF5F5F5},{"dimgray",0x696969},{0,0}
    };
    for (int k = 0; names[k].n; k++) {
        int l = (int)strlen(names[k].n);
        if (i + l <= vlen && ci_equal_n(v + i, names[k].n, l)) {
            int e = i + l;
            if (e >= vlen || v[e] == ' ' || v[e] == ';' || v[e] == ')' || v[e] == ',') {
                *rgb = names[k].c;
                *alpha = (names[k].c == 0xFFFFFF && strcmp(names[k].n, "transparent") == 0) ? 0 : 255;
                return 1;
            }
        }
    }
    return 0;
}

/* 长度值：px / rem / em / pt / % / vh / vw */
static int gfx_len(const char *v, int vlen, int *out) {
    int i = 0;
    while (i < vlen && (v[i] == ' ' || v[i] == '\t')) i++;
    int neg = 0;
    if (i < vlen && (v[i] == '-' || v[i] == '+')) { neg = v[i] == '-'; i++; }
    int iv = 0, any = 0;
    while (i < vlen && v[i] >= '0' && v[i] <= '9') { iv = iv * 10 + (v[i] - '0'); i++; any = 1; }
    int fv = 0, fd = 1;
    if (i < vlen && v[i] == '.') {
        i++;
        while (i < vlen && v[i] >= '0' && v[i] <= '9') { if (fd < 1000) { fv = fv * 10 + (v[i] - '0'); fd *= 10; } i++; any = 1; }
    }
    if (!any) return 0;
    int scaled = iv * 1000 + (fv * 1000) / fd;   /* 千分之一单位 */
    int j = i;
    while (j < vlen && v[j] == ' ') j++;
    if (j < vlen && v[j] == '%') { *out = GV_PCT + (neg ? -scaled / 100 : scaled / 100); return 1; }
    if (j + 2 <= vlen && ci_equal_n(v + j, "rem", 3)) { scaled = scaled * 16 / 1000; }
    else if (j + 2 <= vlen && (v[j] == 'v' || v[j] == 'V') && j + 2 <= vlen && (v[j + 1] == 'h' || v[j + 1] == 'w')) {
        *out = GV_PCT + (neg ? -scaled / 100 : scaled / 100);
        return 1;
    }
    else if (j < vlen && (v[j] == 'e' || v[j] == 'E') && j + 1 < vlen && (v[j + 1] == 'm')) { scaled = scaled * 16 / 1000; }
    else if (j < vlen && (v[j] == 'p' || v[j] == 'P') && j + 1 < vlen && (v[j + 1] == 't' || v[j + 1] == 'T')) { scaled = scaled * 4 / 3 / 1000; }
    else scaled = scaled / 1000;   /* px 或裸数字 */
    *out = neg ? -scaled : scaled;
    return 1;
}

/* 1~4 个长度值 → 上右下左 */
static int gfx_box4(const char *v, int vlen, short *t, short *r, short *b, short *l) {
    int val[4] = {0, 0, 0, 0}, n = 0, i = 0;
    while (i < vlen && n < 4) {
        while (i < vlen && (v[i] == ' ' || v[i] == '\t')) i++;
        if (i >= vlen) break;
        int s = i;
        while (i < vlen && v[i] != ' ' && v[i] != '\t') i++;
        int x = 0;
        if (gfx_len(v + s, i - s, &x)) {
            if (x >= GV_PCT) x = 0;   /* 百分比内边距忽略 */
            if (x > 200) x = 200; if (x < -120) x = -120;
            val[n++] = x;
        } else if (i - s == 4 && ci_equal_n(v + s, "auto", 4)) {
            val[n++] = -30000;        /* auto 标记 */
        }
    }
    if (n == 0) return 0;
    if (n == 1) { *t = *r = *b = *l = (short)val[0]; }
    else if (n == 2) { *t = *b = (short)val[0]; *r = *l = (short)val[1]; }
    else if (n == 3) { *t = (short)val[0]; *r = *l = (short)val[1]; *b = (short)val[2]; }
    else { *t = (short)val[0]; *r = (short)val[1]; *b = (short)val[2]; *l = (short)val[3]; }
    return 1;
}

/* ── CSS 自定义属性（--x: y）收集与 var() 展开 ─────────────── */
static void gfx_collect_vars(void) {
    g_gvar_cnt = 0;
    int n = g_gcss_len;
    for (int i = 0; i + 3 < n; i++) {
        char pre = g_gcss[i];
        if (!(pre == ' ' || pre == ';' || pre == '{' || pre == '\t' || pre == '\n' || pre == '\r')) continue;
        if (g_gcss[i + 1] != '-' || g_gcss[i + 2] != '-') continue;
        int j = i + 3, ns = j;
        while (j < n && ((g_gcss[j] >= 'a' && g_gcss[j] <= 'z') || (g_gcss[j] >= 'A' && g_gcss[j] <= 'Z') ||
                         (g_gcss[j] >= '0' && g_gcss[j] <= '9') || g_gcss[j] == '-' || g_gcss[j] == '_')) j++;
        int ne = j;
        if (ne == ns || j >= n || g_gcss[j] != ':') continue;
        int nl = ne - ns;
        if (nl >= GFX_VAR_NL - 1) continue;
        char nm[GFX_VAR_NL];
        for (int k = 0; k < nl; k++) { char c = g_gcss[ns + k]; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 32); nm[k] = c; }
        nm[nl] = 0;
        j++;
        while (j < n && (g_gcss[j] == ' ' || g_gcss[j] == '\t')) j++;
        int vs = j;
        while (j < n && g_gcss[j] != ';' && g_gcss[j] != '}') j++;
        int ve = j;
        while (ve > vs && (g_gcss[ve - 1] == ' ' || g_gcss[ve - 1] == '\t')) ve--;
        int dup = 0;
        for (int k = 0; k < g_gvar_cnt; k++) if (strcmp(g_gvar_n[k], nm) == 0) { dup = 1; break; }
        if (dup) continue;
        if (g_gvar_cnt >= GFX_MAX_VARS) break;
        int vl = ve - vs;
        if (vl >= GFX_VAR_VL - 1) vl = GFX_VAR_VL - 1;
        memcpy(g_gvar_n[g_gvar_cnt], nm, (unsigned long)nl + 1);
        memcpy(g_gvar_v[g_gvar_cnt], g_gcss + vs, (unsigned long)vl);
        g_gvar_v[g_gvar_cnt][vl] = 0;
        g_gvar_cnt++;
        i = j;
    }
}
static const char *gfx_var_get(const char *name, int nl) {
    char nm[GFX_VAR_NL];
    if (nl >= GFX_VAR_NL - 1) nl = GFX_VAR_NL - 2;
    for (int k = 0; k < nl; k++) { char c = name[k]; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 32); nm[k] = c; }
    nm[nl] = 0;
    for (int k = 0; k < g_gvar_cnt; k++) if (strcmp(g_gvar_n[k], nm) == 0) return g_gvar_v[k];
    return 0;
}
static int gfx_subst_vars(const char *in, int len, char *out, int cap, int depth) {
    int o = 0;
    for (int i = 0; i < len && o < cap - 1; ) {
        if (i + 4 <= len && ci_equal_n(in + i, "var(", 4)) {
            int d = 1, j = i + 4;
            while (j < len && d > 0) { if (in[j] == '(') d++; else if (in[j] == ')') d--; if (d > 0) j++; }
            int inner_s = i + 4, inner_e = j;
            /* 找顶层逗号 */
            int comma = -1, dd = 0;
            for (int k = inner_s; k < inner_e; k++) {
                if (in[k] == '(') dd++;
                else if (in[k] == ')') dd--;
                else if (in[k] == ',' && dd == 0) { comma = k; break; }
            }
            int ns = inner_s;
            while (ns < inner_e && (in[ns] == ' ' || in[ns] == '\t')) ns++;
            int ne = comma >= 0 ? comma : inner_e;
            while (ne > ns && (in[ne - 1] == ' ' || in[ne - 1] == '\t')) ne--;
            const char *val = 0;
            int vl = 0;
            if (ne - ns > 2 && in[ns] == '-' && in[ns + 1] == '-') {
                val = gfx_var_get(in + ns + 2, ne - ns - 2);
                if (val) vl = (int)strlen(val);
            }
            if (val && depth < 3) {
                o += gfx_subst_vars(val, vl, out + o, cap - 1 - o, depth + 1);
            } else if (comma >= 0) {
                int fs = comma + 1, fe = inner_e;
                while (fs < fe && (in[fs] == ' ' || in[fs] == '\t')) fs++;
                if (depth < 3) o += gfx_subst_vars(in + fs, fe - fs, out + o, cap - 1 - o, depth + 1);
            }
            i = (j < len) ? j + 1 : len;
            continue;
        }
        out[o++] = in[i++];
    }
    out[o] = 0;
    return o;
}

/* ── 声明解析：GS 字段合并 ───────────────────────────────── */
static int gfx_bgi_intern(const char *url, int ulen) {
    if (ulen <= 0) return 0;
    if (ulen >= GFX_BGI_URL - 1) ulen = GFX_BGI_URL - 2;
    if (g_gbgi_n >= GFX_BGI_MAX - 1) return 0;
    for (int k = 1; k <= g_gbgi_n; k++) {
        if ((int)strlen(g_gbgi[k]) == ulen && strncmp(g_gbgi[k], url, (unsigned long)ulen) == 0) return k;
    }
    g_gbgi_n++;
    memcpy(g_gbgi[g_gbgi_n], url, (unsigned long)ulen);
    g_gbgi[g_gbgi_n][ulen] = 0;
    return g_gbgi_n;
}
/* 提取 url(...)，跳过 data: */
static int gfx_extract_url(const char *v, int vlen, char *out, int cap) {
    for (int i = 0; i + 4 <= vlen; i++) {
        if (ci_equal_n(v + i, "url(", 4)) {
            int j = i + 4;
            while (j < vlen && (v[j] == ' ' || v[j] == '\t')) j++;
            char q = 0;
            if (j < vlen && (v[j] == '"' || v[j] == '\'')) { q = v[j]; j++; }
            int s = j;
            if (q) { while (j < vlen && v[j] != q) j++; }
            else { while (j < vlen && v[j] != ')' && v[j] != ' ' && v[j] != '\t') j++; }
            int e = j;
            if (e - s >= 5 && ci_equal_n(v + s, "data:", 5)) return 0;
            int l = e - s;
            if (l <= 0 || l >= cap) return 0;
            memcpy(out, v + s, (unsigned long)l);
            out[l] = 0;
            return 1;
        }
    }
    return 0;
}
/* 从渐变文本中取首尾两个颜色 */
static int gfx_grad_colors(const char *v, int vlen, unsigned *c1, int *a1, unsigned *c2, int *a2) {
    int got = 0;
    unsigned fc = 0, lc = 0; int fa = 255, la = 255;
    for (int i = 0; i < vlen; i++) {
        if (v[i] == '#' || ((v[i] == 'r' || v[i] == 'R') && i + 3 < vlen && ci_equal_n(v + i, "rgb", 3))) {
            unsigned c; int a;
            if (gfx_color(v + i, vlen - i, &c, &a)) {
                if (!got) { fc = c; fa = a; }
                lc = c; la = a; got++;
                if (v[i] == '#') { i += 3; while (i < vlen && gfx_hex(v[i]) >= 0) i++; i--; }
                else { while (i < vlen && v[i] != ')') i++; }
            }
        } else {
            for (int k = 0; k < 18; k++) {
                static const char *nm[] = {"transparent","white","black","gray","red","blue","green","yellow","orange",0};
                if (!nm[k]) break;
                int l = (int)strlen(nm[k]);
                if (i + l <= vlen && ci_equal_n(v + i, nm[k], l) && (i == 0 || !((v[i-1] >= 'a' && v[i-1] <= 'z') || (v[i-1] >= 'A' && v[i-1] <= 'Z')))) {
                    unsigned c; int a;
                    if (gfx_color(v + i, l, &c, &a)) {
                        if (!got) { fc = c; fa = a; }
                        lc = c; la = a; got++;
                        i += l - 1;
                    }
                    break;
                }
            }
        }
    }
    if (got == 0) return 0;
    *c1 = fc; *a1 = fa; *c2 = lc; *a2 = la;
    return 1;
}

static int gfx_apply_decl(const char *d, int len, GS *g) {
    char buf[1100];
    int bl = gfx_subst_vars(d, len, buf, (int)sizeof(buf) - 1, 0);
    if (bl < 0) bl = 0;
    buf[bl] = 0;
    int changed = 0, i = 0;
    while (i < bl) {
        while (i < bl && (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\n' || buf[i] == '\r' || buf[i] == ';')) i++;
        if (i >= bl) break;
        int ks = i;
        while (i < bl && buf[i] != ':' && buf[i] != ';' && buf[i] != '}') i++;
        if (i >= bl) break;
        if (buf[i] != ':') { i++; continue; }
        int ke = i++;
        int vs = i;
        while (i < bl && buf[i] != ';' && buf[i] != '}') i++;
        int ve = i;
        if (i < bl && buf[i] == ';') i++;
        while (ks < ke && (buf[ks] == ' ' || buf[ks] == '\t')) ks++;
        while (ke > ks && (buf[ke - 1] == ' ' || buf[ke - 1] == '\t')) ke--;
        while (vs < ve && (buf[vs] == ' ' || buf[vs] == '\t')) vs++;
        while (ve > vs && (buf[ve - 1] == ' ' || buf[ve - 1] == '\t')) ve--;
        int kn = ke - ks, vn = ve - vs;
        if (kn <= 0 || vn <= 0) continue;
        const char *v = buf + vs;
        char k[24];
        int kk = 0;
        for (; kk < kn && kk < 23; kk++) { char c = buf[ks + kk]; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 32); k[kk] = c; }
        k[kk] = 0;

        if (strcmp(k, "color") == 0) {
            unsigned c; int a;
            if (gfx_color(v, vn, &c, &a)) { g->fg = c; g->has_fg = 1; changed++; }
        } else if (strcmp(k, "background-color") == 0) {
            unsigned c; int a;
            if (gfx_color(v, vn, &c, &a)) { g->bg = c; g->bg_a = (unsigned char)a; g->has_bg = 1; changed++; }
        } else if (strcmp(k, "background-image") == 0) {
            char u[GFX_BGI_URL];
            if (gfx_ci_has(v, vn, "gradient(")) {
                unsigned c1, c2; int a1, a2;
                if (gfx_grad_colors(v, vn, &c1, &a1, &c2, &a2) && a1 == 255 && a2 == 255) {
                    g->bg = c1; g->bg2 = c2; g->has_grad = 1; g->has_bg = 1; g->bg_a = 255;
                    if (a1 != 255) { g->has_bg = 0; g->has_grad = 0; }
                    changed++;
                }
            } else if (gfx_extract_url(v, vn, u, (int)sizeof(u))) {
                int idx = gfx_bgi_intern(u, (int)strlen(u));
                if (idx) { g->bgi = (unsigned char)idx; changed++; }
            }
        } else if (strcmp(k, "background") == 0) {
            char u[GFX_BGI_URL];
            if (gfx_extract_url(v, vn, u, (int)sizeof(u))) {
                int idx = gfx_bgi_intern(u, (int)strlen(u));
                if (idx) { g->bgi = (unsigned char)idx; changed++; }
            }
            if (gfx_ci_has(v, vn, "gradient(")) {
                unsigned c1, c2; int a1, a2;
                if (gfx_grad_colors(v, vn, &c1, &a1, &c2, &a2) && a1 == 255 && a2 == 255) {
                    g->bg = c1; g->bg2 = c2; g->has_grad = 1; g->has_bg = 1; g->bg_a = 255; changed++;
                }
            } else if (!gfx_ci_has(v, vn, "url(")) {
                unsigned c; int a;
                /* 整个值或其中第一个颜色 token */
                if (gfx_color(v, vn, &c, &a) ||
                    ((v[0] != 'n' && v[0] != 'N') && gfx_grad_colors(v, vn, &c, &a, &c, &a))) {
                    g->bg = c; g->bg_a = (unsigned char)a; g->has_bg = 1; changed++;
                }
            }
        } else if (strcmp(k, "border-radius") == 0) {
            int x = 0;
            for (int t = 0; t < vn; t++) if (v[t] == '%') { x = 127; break; }
            if (x != 127) { if (gfx_len(v, vn, &x)) { if (x >= GV_PCT) x = 127; if (x > 127) x = 127; if (x < 0) x = 0; } }
            g->rad = (short)x; changed++;
        } else if (strcmp(k, "border") == 0 || strcmp(k, "border-top") == 0 || strcmp(k, "border-bottom") == 0 ||
                   strcmp(k, "border-left") == 0 || strcmp(k, "border-right") == 0) {
            if (strcmp(k, "border") != 0) continue;
            if (gfx_ci_eq(v, vn, "none") || gfx_ci_eq(v, vn, "0")) { g->bw = 0; g->has_brd = 0; changed++; continue; }
            int w = 0;
            unsigned c = 0; int a = 255, hc = 0;
            int t = 0;
            while (t < vn) {
                while (t < vn && (v[t] == ' ' || v[t] == '\t')) t++;
                int ts = t;
                if (t + 4 <= vn && (v[t] == 'r' || v[t] == 'R') && t + 3 < vn && ci_equal_n(v + t, "rgb", 3)) {
                    t += 3; if (t < vn && v[t] == 'a') t++;
                    while (t < vn && v[t] != ')') t++;
                    if (t < vn) t++;
                } else {
                    while (t < vn && v[t] != ' ' && v[t] != '\t') t++;
                }
                if (t == ts) break;
                int tl = t - ts;
                unsigned cc; int aa;
                if (gfx_color(v + ts, tl, &cc, &aa)) { c = cc; a = aa; hc = 1; }
                else { int x; if (!w && gfx_len(v + ts, tl, &x) && x > 0 && x < GV_PCT) w = x; }
            }
            if (w > 0) { g->bw = (short)(w > 20 ? 20 : w); g->brd = hc ? c : 0; g->brd_a = (unsigned char)(hc ? a : 255); g->has_brd = 1; changed++; }
            else if (hc) { g->brd = c; g->brd_a = (unsigned char)a; g->has_brd = 1; changed++; }
        } else if (strcmp(k, "display") == 0) {
            if (gfx_ci_eq(v, vn, "none")) g->disp = 5;
            else if (gfx_ci_eq(v, vn, "block") || gfx_ci_eq(v, vn, "flow-root") || gfx_ci_eq(v, vn, "grid") || gfx_ci_eq(v, vn, "list-item")) g->disp = 1;
            else if (gfx_ci_eq(v, vn, "flex") || gfx_ci_eq(v, vn, "inline-flex")) g->disp = 4;
            else if (gfx_ci_eq(v, vn, "inline-block") || gfx_ci_eq(v, vn, "inline-grid")) g->disp = 3;
            else if (gfx_ci_eq(v, vn, "inline")) g->disp = 2;
            changed++;
        } else if (strcmp(k, "position") == 0) {
            if (gfx_ci_eq(v, vn, "absolute")) g->pos = 2; else if (gfx_ci_eq(v, vn, "fixed")) g->pos = 3; else if (gfx_ci_eq(v, vn, "relative")) g->pos = 1; else g->pos = 0;
            changed++;
        } else if (strcmp(k, "left") == 0) { int x; if (gfx_len(v, vn, &x)) { g->left = x; g->lset = 1; changed++; } }
        else if (strcmp(k, "top") == 0) { int x; if (gfx_len(v, vn, &x)) { g->top = x; g->tset = 1; changed++; } }
        else if (strcmp(k, "right") == 0) { int x; if (gfx_len(v, vn, &x)) { g->right = x; g->rset = 1; changed++; } }
        else if (strcmp(k, "bottom") == 0) { int x; if (gfx_len(v, vn, &x)) { g->bottom = x; g->bset = 1; changed++; } }
        else if (strcmp(k, "inset") == 0) { if (gfx_ci_eq(v, vn, "0")) { g->left = g->top = g->right = g->bottom = 0; g->lset = g->tset = g->rset = g->bset = 1; changed++; } }
        else if (strcmp(k, "width") == 0) { int x; if (gfx_len(v, vn, &x)) { g->w = x; g->wset = 1; changed++; } }
        else if (strcmp(k, "height") == 0) { int x; if (gfx_len(v, vn, &x)) { g->h = x; g->hset = 1; changed++; } }
        else if (strcmp(k, "max-width") == 0) { int x; if (gfx_len(v, vn, &x)) { if (x != GV_UNSET && !(x >= GV_PCT && x == GV_PCT)) { g->maxw = x; g->mwset = 1; changed++; } } }
        else if (strcmp(k, "min-height") == 0) { int x; if (gfx_len(v, vn, &x)) { if (x < GV_PCT && x > 0 && x < 3000) { g->minh = (short)x; changed++; } } }
        else if (strcmp(k, "max-height") == 0) { int x; if (gfx_len(v, vn, &x)) { if (x < GV_PCT && x > 0 && x < 3000) { g->maxh = (short)x; changed++; } } }
        else if (strcmp(k, "padding") == 0) { short t, r, b, l; if (gfx_box4(v, vn, &t, &r, &b, &l)) { g->pt = t; g->pr = r; g->pb = b; g->pl = l; changed++; } }
        else if (strcmp(k, "padding-left") == 0) { int x; if (gfx_len(v, vn, &x) && x < GV_PCT) { g->pl = (short)x; changed++; } }
        else if (strcmp(k, "padding-right") == 0) { int x; if (gfx_len(v, vn, &x) && x < GV_PCT) { g->pr = (short)x; changed++; } }
        else if (strcmp(k, "padding-top") == 0) { int x; if (gfx_len(v, vn, &x) && x < GV_PCT) { g->pt = (short)x; changed++; } }
        else if (strcmp(k, "padding-bottom") == 0) { int x; if (gfx_len(v, vn, &x) && x < GV_PCT) { g->pb = (short)x; changed++; } }
        else if (strcmp(k, "margin") == 0) { short t, r, b, l; if (gfx_box4(v, vn, &t, &r, &b, &l)) { g->mt = t; g->mr = r; g->mb = b; g->ml = l; changed++; } }
        else if (strcmp(k, "margin-left") == 0) { int x; if (gfx_len(v, vn, &x) && x < GV_PCT) { g->ml = (short)x; changed++; } else if (gfx_ci_eq(v, vn, "auto")) { g->ml = -30000; changed++; } }
        else if (strcmp(k, "margin-right") == 0) { int x; if (gfx_len(v, vn, &x) && x < GV_PCT) { g->mr = (short)x; changed++; } }
        else if (strcmp(k, "margin-top") == 0) { int x; if (gfx_len(v, vn, &x) && x < GV_PCT) { g->mt = (short)x; changed++; } }
        else if (strcmp(k, "margin-bottom") == 0) { int x; if (gfx_len(v, vn, &x) && x < GV_PCT) { g->mb = (short)x; changed++; } }
        else if (strcmp(k, "font-size") == 0) { int x; if (gfx_len(v, vn, &x) && x < GV_PCT && x > 0) { if (x > 90) x = 90; g->fs = x; changed++; } }
        else if (strcmp(k, "font-weight") == 0) {
            if (gfx_ci_has(v, vn, "bold") || gfx_ci_has(v, vn, "700") || gfx_ci_has(v, vn, "800") || gfx_ci_has(v, vn, "900")) { g->bold = 1; g->has_bold = 1; changed++; }
            else if (gfx_ci_has(v, vn, "normal") || gfx_ci_has(v, vn, "400")) { g->bold = 0; g->has_bold = 1; changed++; }
        } else if (strcmp(k, "font") == 0) {
            int t = 0;
            while (t < vn) {
                while (t < vn && v[t] == ' ') t++;
                int ts = t;
                while (t < vn && v[t] != ' ') t++;
                int tl = t - ts;
                if (tl <= 0) break;
                if ((tl == 4 && ci_equal_n(v + ts, "bold", 4)) || (tl >= 3 && v[ts] >= '6' && v[ts] <= '9' && tl <= 3)) { g->bold = 1; g->has_bold = 1; }
                int x;
                if (gfx_len(v + ts, tl, &x) && x < GV_PCT && x >= 8 && x <= 90) { g->fs = x; }
            }
            changed++;
        } else if (strcmp(k, "text-align") == 0) {
            if (gfx_ci_eq(v, vn, "center")) g->align_txt = 2;
            else if (gfx_ci_eq(v, vn, "right")) g->align_txt = 3;
            else if (gfx_ci_eq(v, vn, "left")) g->align_txt = 1;
            else g->align_txt = 0;
            changed++;
        } else if (strcmp(k, "white-space") == 0) {
            if (gfx_ci_has(v, vn, "nowrap")) { g->nowrap = 1; changed++; }
            else if (gfx_ci_has(v, vn, "normal")) { g->nowrap = 0; changed++; }
        } else if (strcmp(k, "overflow") == 0 || strcmp(k, "overflow-x") == 0 || strcmp(k, "overflow-y") == 0) {
            if (gfx_ci_has(v, vn, "hidden")) { g->ovf = 1; changed++; }
        } else if (strcmp(k, "flex-direction") == 0) {
            g->fdir = gfx_ci_has(v, vn, "column") ? 1 : 0; changed++;
        } else if (strcmp(k, "justify-content") == 0) {
            if (gfx_ci_has(v, vn, "center")) g->just = 1;
            else if (gfx_ci_has(v, vn, "space-between")) g->just = 3;
            else if (gfx_ci_has(v, vn, "flex-end") || gfx_ci_has(v, vn, "end")) g->just = 2;
            else g->just = 0;
            changed++;
        } else if (strcmp(k, "align-items") == 0) {
            if (gfx_ci_has(v, vn, "center")) g->align = 1;
            else if (gfx_ci_has(v, vn, "flex-end") || gfx_ci_has(v, vn, "end")) g->align = 2;
            else g->align = 0;
            changed++;
        } else if (strcmp(k, "flex") == 0 || strcmp(k, "flex-grow") == 0) {
            if (v[0] == '1' || v[0] == '2' || gfx_ci_has(v, vn, "auto") || (vn >= 5 && ci_equal_n(v, "flex", 4) == 0)) { g->grow = 1; changed++; }
        } else if (strcmp(k, "gap") == 0 || strcmp(k, "column-gap") == 0) {
            int x; if (gfx_len(v, vn, &x) && x < GV_PCT && x >= 0) { if (x > 40) x = 40; g->gap = (unsigned char)x; changed++; }
        } else if (strcmp(k, "z-index") == 0) {
            int neg = 0, t = 0, x = 0;
            if (t < vn && v[t] == '-') { neg = 1; t++; }
            while (t < vn && v[t] >= '0' && v[t] <= '9') { x = x * 10 + (v[t] - '0'); t++; }
            if (t > 0) { if (neg) x = -x; if (x > 30) x = 30; if (x < -10) x = -10; g->z = x; changed++; }
        } else if (strcmp(k, "opacity") == 0) {
            if (vn >= 1 && (v[0] == '0')) { if (vn == 1 || v[1] == '.' || v[1] == ' ') { g->hidden = 1; changed++; } }
        } else if (strcmp(k, "visibility") == 0) {
            if (gfx_ci_has(v, vn, "hidden")) { g->hidden = 1; changed++; }
            else if (gfx_ci_has(v, vn, "visible")) { g->hidden = 0; changed++; }
        }
    }
    return changed;
}

static void gfx_gs_merge(GS *d, const GS *r) {
    if (r->has_fg) { d->fg = r->fg; d->has_fg = 1; }
    if (r->has_bg) { d->bg = r->bg; d->bg_a = r->bg_a; d->has_bg = 1; }
    if (r->has_grad) { d->bg2 = r->bg2; d->has_grad = 1; }
    if (r->has_brd) { d->brd = r->brd; d->brd_a = r->brd_a; d->has_brd = 1; }
    if (r->bw) d->bw = r->bw;
    if (r->mwset) { d->maxw = r->maxw; d->mwset = 1; }
    if (r->wset) { d->w = r->w; d->wset = 1; }
    if (r->hset) { d->h = r->h; d->hset = 1; }
    if (r->lset) { d->left = r->left; d->lset = 1; }
    if (r->tset) { d->top = r->top; d->tset = 1; }
    if (r->rset) { d->right = r->right; d->rset = 1; }
    if (r->bset) { d->bottom = r->bottom; d->bset = 1; }
    if (r->fs) d->fs = r->fs;
    if (r->disp) d->disp = r->disp;
    if (r->pos) d->pos = r->pos;
    if (r->fdir) d->fdir = r->fdir;
    if (r->just) d->just = r->just;
    if (r->align) d->align = r->align;
    if (r->rad) d->rad = r->rad;
    if (r->bgi) d->bgi = r->bgi;
    if (r->has_bold) { d->bold = r->bold; d->has_bold = 1; }
    if (r->align_txt) d->align_txt = r->align_txt;
    if (r->nowrap) d->nowrap = 1;
    if (r->hidden) d->hidden = 1;
    if (r->pt) d->pt = r->pt; if (r->pr) d->pr = r->pr; if (r->pb) d->pb = r->pb; if (r->pl) d->pl = r->pl;
    if (r->mt) d->mt = r->mt; if (r->mr) d->mr = r->mr; if (r->mb) d->mb = r->mb; if (r->ml) d->ml = r->ml;
    if (r->grow) d->grow = 1;
    if (r->gap) d->gap = r->gap;
    if (r->z) d->z = r->z;
    if (r->ovf) d->ovf = 1;
    if (r->minh) d->minh = r->minh;
    if (r->maxh) d->maxh = r->maxh;
}

/* ── 媒体查询匹配（视口 1024x768） ─────────────────────────── */
static int gfx_media_match(const char *c, int n) {
    /* 逗号分隔的 OR 列表 */
    int a = 0;
    while (a <= n) {
        int b = a;
        while (b < n && c[b] != ',') b++;
        int ok = 1, has = 0;
        int i = a;
        while (i < b) {
            if (c[i] == '(') {
                int j = i + 1;
                while (j < b && c[j] != ')') j++;
                int pl = j - i - 1;
                const char *p = c + i + 1;
                int v = 0;
                if (gfx_ci_has(p, pl, "max-width")) {
                    const char *q = p; int ql = pl;
                    while (ql > 0 && *q != ':') { q++; ql--; }
                    int x; if (ql > 1 && gfx_len(q + 1, ql - 1, &x) && x < GV_PCT) { ok &= (1024 <= x); has++; }
                } else if (gfx_ci_has(p, pl, "min-width")) {
                    const char *q = p; int ql = pl;
                    while (ql > 0 && *q != ':') { q++; ql--; }
                    int x; if (ql > 1 && gfx_len(q + 1, ql - 1, &x) && x < GV_PCT) { ok &= (1024 >= x); has++; }
                } else if (gfx_ci_has(p, pl, "max-height")) {
                    const char *q = p; int ql = pl;
                    while (ql > 0 && *q != ':') { q++; ql--; }
                    int x; if (ql > 1 && gfx_len(q + 1, ql - 1, &x) && x < GV_PCT) { ok &= (768 <= x); has++; }
                } else if (gfx_ci_has(p, pl, "min-height")) {
                    const char *q = p; int ql = pl;
                    while (ql > 0 && *q != ':') { q++; ql--; }
                    int x; if (ql > 1 && gfx_len(q + 1, ql - 1, &x) && x < GV_PCT) { ok &= (768 >= x); has++; }
                } else if (gfx_ci_has(p, pl, "dark")) { ok = 0; has++; }
                else if (gfx_ci_has(p, pl, "forced-colors") || gfx_ci_has(p, pl, "high-contrast") || gfx_ci_has(p, pl, "prefers-contrast") || gfx_ci_has(p, pl, "inverted")) { ok = 0; has++; }
                else if (gfx_ci_has(p, pl, "prefers-reduced-motion")) { ok = 0; has++; }
                i = j + 1;
                continue;
            }
            i++;
        }
        (void)has;
        if (ok) return 1;
        a = b + 1;
    }
    return 0;
}

static void gfx_add_rule(const char *sel, int sl, const char *decl, int dl) {
    if (g_ngrule >= GFX_MAX_RULES || sl <= 0 || sl >= GFX_SEL_MAX || dl <= 0) return;
    char sb[GFX_SEL_MAX];
    int o = 0, lastsp = 1;
    for (int i = 0; i < sl; i++) {
        char c = sel[i];
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 32);
        if (c == ' ') { if (lastsp) continue; lastsp = 1; }
        else lastsp = 0;
        if (o < GFX_SEL_MAX - 1) sb[o++] = c;
    }
    while (o > 0 && sb[o - 1] == ' ') o--;
    sb[o] = 0;
    if (o == 0) return;
    for (int i = 0; i < o; i++) if (sb[i] == ':' || sb[i] == '[' || sb[i] == '+' || sb[i] == '~' || sb[i] == '@' || sb[i] == '(') return;
    if (strstr(sb, "::")) return;
    GS st;
    memset(&st, 0, sizeof(st));
    int ch = gfx_apply_decl(decl, dl, &st);
    if (ch <= 0) return;
    /* 特指度：id*100 + class*10 + tag */
    int ids = 0, cls = 0, tags = 0, i = 0;
    while (sb[i]) {
        if (sb[i] == '#') { ids++; i++; while (sb[i] && sb[i] != ' ' && sb[i] != '.' && sb[i] != '#') i++; }
        else if (sb[i] == '.') { cls++; i++; while (sb[i] && sb[i] != ' ' && sb[i] != '.' && sb[i] != '#') i++; }
        else if (sb[i] == ' ' || sb[i] == '>') i++;
        else { tags++; while (sb[i] && sb[i] != ' ' && sb[i] != '.' && sb[i] != '#') i++; }
    }
    GRule *r = &g_grule[g_ngrule++];
    memcpy(r->sel, sb, (unsigned long)o + 1);
    r->spec = (unsigned short)(ids * 100 + cls * 10 + tags);
    r->st = st;
}

static void gfx_parse_css_text(const char *s, int n, int depth) {
    int i = 0;
    if (depth > 3) return;
    while (i < n) {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
        if (i >= n) break;
        if (s[i] == '}') { i++; continue; }
        if (s[i] == '@') {
            int ws = i + 1, we = ws;
            while (we < n && ((s[we] >= 'a' && s[we] <= 'z') || (s[we] >= 'A' && s[we] <= 'Z') || s[we] == '-')) we++;
            int j = we;
            while (j < n && s[j] != '{' && s[j] != ';' && s[j] != '}') j++;
            if (j >= n) break;
            if (s[j] != '{') { i = j + 1; continue; }
            /* 找配对 '}' */
            int d = 1, k = j + 1;
            while (k < n && d > 0) { if (s[k] == '{') d++; else if (s[k] == '}') d--; if (d > 0) k++; }
            int inner_s = j + 1, inner_e = k;
            int wl = we - ws;
            if (wl == 5 && ci_equal_n(s + ws, "media", 5)) {
                if (gfx_media_match(s + we, j - we)) gfx_parse_css_text(s + inner_s, inner_e - inner_s, depth + 1);
            } else if (wl == 8 && ci_equal_n(s + ws, "supports", 8)) {
                gfx_parse_css_text(s + inner_s, inner_e - inner_s, depth + 1);
            }
            i = (k < n) ? k + 1 : n;
            continue;
        }
        int ss = i;
        while (i < n && s[i] != '{' && s[i] != '}') i++;
        if (i >= n) break;
        if (s[i] == '}') { i++; continue; }
        int se = i++;
        int bs = i;
        while (i < n && s[i] != '}') { if (s[i] == '{') { /* 嵌套异常：跳到配对 */ int d = 1; i++; while (i < n && d > 0) { if (s[i] == '{') d++; else if (s[i] == '}') d--; i++; } continue; } i++; }
        int be = i;
        if (i < n) i++;
        /* 逗号分隔选择器列表 */
        int a = ss;
        while (a < se) {
            int b = a;
            while (b < se && s[b] != ',') b++;
            gfx_add_rule(s + a, b - a, s + bs, be - bs);
            a = b + 1;
        }
    }
}

/* ── 选择器匹配 ─────────────────────────────────────────── */
static int gfx_class_has_n(const char *cls, const char *name, int nl) {
    int i = 0;
    while (cls[i]) {
        while (cls[i] == ' ' || cls[i] == '\t' || cls[i] == '\n') i++;
        int s = i;
        while (cls[i] && cls[i] != ' ' && cls[i] != '\t' && cls[i] != '\n') i++;
        if (i - s == nl && strncmp(cls + s, name, (unsigned long)nl) == 0) return 1;
        if (i == s) i++;
    }
    return 0;
}
static int gfx_comp_match(const char *t, int tl, int node) {
    int i = 0;
    if (tl <= 0) return 1;
    if (t[0] == '*') i = 1;
    else if (t[0] != '.' && t[0] != '#') {
        int s = 0;
        while (i < tl && t[i] != '.' && t[i] != '#') i++;
        int nl = i - s;
        const char *tg = g_gtag[node];
        int tagl = (int)strlen(tg);
        if (nl != tagl || !ci_equal_n(t + s, tg, nl)) return 0;
    }
    while (i < tl) {
        char c = t[i++];
        int s = i;
        while (i < tl && t[i] != '.' && t[i] != '#') i++;
        int vl = i - s;
        if (vl <= 0) return 0;
        if (c == '.') {
            if (!gfx_class_has_n(g_gcls[node], t + s, vl)) return 0;
        } else if (c == '#') {
            int gl = (int)strlen(g_gid[node]);
            if (gl != vl || strncmp(g_gid[node], t + s, (unsigned long)vl) != 0) return 0;
        } else return 0;
    }
    return 1;
}
static int gfx_sel_match(const char *sel, int node) {
    int end = (int)strlen(sel);
    while (end > 0 && (sel[end - 1] == ' ' || sel[end - 1] == '>')) end--;
    if (end <= 0) return 0;
    int st = end;
    while (st > 0 && sel[st - 1] != ' ' && sel[st - 1] != '>') st--;
    if (!gfx_comp_match(sel + st, end - st, node)) return 0;
    int pos = st;
    int d = g_gn[node].parent;
    while (pos > 0) {
        while (pos > 0 && (sel[pos - 1] == ' ' || sel[pos - 1] == '>')) pos--;
        if (pos == 0) break;
        int e2 = pos, s2 = pos;
        while (s2 > 0 && sel[s2 - 1] != ' ' && sel[s2 - 1] != '>') s2--;
        int found = 0;
        while (d > 0) {
            if (gfx_comp_match(sel + s2, e2 - s2, d)) { found = 1; d = g_gn[d].parent; break; }
            d = g_gn[d].parent;
        }
        if (!found) return 0;
        pos = s2;
    }
    return 1;
}

/* ── HTML → 节点树 ───────────────────────────────────────── */
static int gfx_new_node(int parent, int elem, const char *tag, int taglen, int aoff, int alen) {
    if (g_gn_nodes >= GFX_MAX_NODES) return -1;
    int id = g_gn_nodes++;
    GNode *nd = &g_gn[id];
    memset(nd, 0, sizeof(*nd));
    nd->parent = parent; nd->first = nd->last = nd->next = -1;
    nd->elem = elem; nd->aoff = aoff; nd->alen = alen;
    g_gtag[id][0] = 0; g_gcls[id][0] = 0; g_gid[id][0] = 0;
    if (tag) {
        int k = 0;
        for (; k < taglen && k < GFX_TAG_LEN - 1; k++) g_gtag[id][k] = tag[k];
        g_gtag[id][k] = 0;
    }
    if (parent >= 0) {
        if (g_gn[parent].last >= 0) g_gn[g_gn[parent].last].next = id;
        else g_gn[parent].first = id;
        g_gn[parent].last = id;
    }
    if (elem && aoff >= 0) {
        gfx_attr_raw(aoff, alen, "id", g_gid[id], GFX_ID_LEN);
        gfx_attr_raw(aoff, alen, "class", g_gcls[id], GFX_CLS_LEN);
    }
    return id;
}

static void gfx_add_text(int parent, const char *s, int n) {
    if (parent < 0 || !g_gn[parent].elem) return;
    int start = g_gtext_len, lastsp = 1;
    for (int i = 0; i < n && g_gtext_len < GFX_TEXT_CAP - 8; ) {
        unsigned char c = (unsigned char)s[i];
        if (c == '&') {
            if (i + 5 <= n && strncmp(s + i, "&amp;", 5) == 0) { g_gtext[g_gtext_len++] = '&'; i += 5; lastsp = 0; continue; }
            if (i + 4 <= n && strncmp(s + i, "&lt;", 4) == 0) { g_gtext[g_gtext_len++] = '<'; i += 4; lastsp = 0; continue; }
            if (i + 4 <= n && strncmp(s + i, "&gt;", 4) == 0) { g_gtext[g_gtext_len++] = '>'; i += 4; lastsp = 0; continue; }
            if (i + 6 <= n && strncmp(s + i, "&quot;", 6) == 0) { g_gtext[g_gtext_len++] = '"'; i += 6; lastsp = 0; continue; }
            if (i + 6 <= n && strncmp(s + i, "&apos;", 6) == 0) { g_gtext[g_gtext_len++] = '\''; i += 6; lastsp = 0; continue; }
            if (i + 5 <= n && strncmp(s + i, "&#39;", 5) == 0) { g_gtext[g_gtext_len++] = '\''; i += 5; lastsp = 0; continue; }
            if (i + 6 <= n && strncmp(s + i, "&nbsp;", 6) == 0) { if (!lastsp) { g_gtext[g_gtext_len++] = ' '; lastsp = 1; } i += 6; continue; }
            if (i + 2 < n && s[i + 1] == '#') {
                int j = i + 2, cp = 0, any = 0;
                while (j < n && s[j] >= '0' && s[j] <= '9') { cp = cp * 10 + (s[j] - '0'); j++; any = 1; }
                if (any && j < n && s[j] == ';') {
                    if (cp == 32 || cp == 160) { if (!lastsp) { g_gtext[g_gtext_len++] = ' '; lastsp = 1; } }
                    else if (cp > 0 && cp < 0x80) { g_gtext[g_gtext_len++] = (char)cp; lastsp = 0; }
                    else if (cp >= 0x80 && cp < 0x800) {
                        g_gtext[g_gtext_len++] = (char)(0xC0 | (cp >> 6));
                        g_gtext[g_gtext_len++] = (char)(0x80 | (cp & 0x3F));
                        lastsp = 0;
                    } else if (cp >= 0x800 && cp < 0x10000) {
                        g_gtext[g_gtext_len++] = (char)(0xE0 | (cp >> 12));
                        g_gtext[g_gtext_len++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                        g_gtext[g_gtext_len++] = (char)(0x80 | (cp & 0x3F));
                        lastsp = 0;
                    }
                    i = j + 1;
                    continue;
                }
            }
            g_gtext[g_gtext_len++] = '&'; lastsp = 0; i++;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f') {
            if (!lastsp) { g_gtext[g_gtext_len++] = ' '; lastsp = 1; }
            i++;
            continue;
        }
        if (c == '<') break;
        g_gtext[g_gtext_len++] = (char)c;
        lastsp = 0;
        i++;
    }
    int endp = g_gtext_len;
    while (endp > start && g_gtext[endp - 1] == ' ') endp--;
    if (endp <= start) { g_gtext_len = start; return; }
    g_gtext_len = endp;
    int id = gfx_new_node(parent, 0, 0, 0, -1, -1);
    if (id < 0) { g_gtext_len = start; return; }
    g_gn[id].toff = start;
    g_gn[id].tlen = endp - start;
}

static int gfx_is_void(const char *t) {
    static const char *v[] = {"area","base","br","col","embed","hr","img","input","link","meta","param","source","track","wbr",0};
    for (int i = 0; v[i]; i++) if (strcmp(t, v[i]) == 0) return 1;
    return 0;
}

static void gfx_build_tree(void) {
    g_gn_nodes = 0; g_gtext_len = 0;
    g_gn_root = gfx_new_node(-1, 1, "#doc", 4, -1, -1);
    int stk[96]; int sp = 0;
    stk[sp++] = g_gn_root;
    int i = 0, n = g_dom_len;
    while (i < n && g_gn_nodes < GFX_MAX_NODES - 6) {
        char c = g_dom[i];
        if (c != '<') {
            int s = i;
            while (i < n && g_dom[i] != '<') i++;
            int cur = stk[sp - 1];
            if (cur > 0 && g_gn[cur].elem) gfx_add_text(cur, g_dom + s, i - s);
            continue;
        }
        if (i + 1 < n && g_dom[i + 1] == '!') {
            if (i + 3 < n && g_dom[i + 2] == '-' && g_dom[i + 3] == '-') {
                i += 4;
                while (i + 2 < n && !(g_dom[i] == '-' && g_dom[i + 1] == '-' && g_dom[i + 2] == '>')) i++;
                i += 3;
                continue;
            }
            while (i < n && g_dom[i] != '>') i++;
            i++;
            continue;
        }
        if (i + 1 < n && g_dom[i + 1] == '/') {
            int j = i + 2;
            char tag[GFX_TAG_LEN]; int k = 0;
            while (j < n && g_dom[j] != '>' && g_dom[j] != ' ') {
                if (k < GFX_TAG_LEN - 1) { char x = g_dom[j]; if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 32); tag[k++] = x; }
                j++;
            }
            tag[k] = 0;
            while (j < n && g_dom[j] != '>') j++;
            i = j + 1;
            for (int d = sp - 1; d >= 1; d--) {
                if (strcmp(g_gtag[stk[d]], tag) == 0) { sp = d; break; }
            }
            continue;
        }
        int j = i + 1;
        char tag[GFX_TAG_LEN]; int k = 0;
        while (j < n && ((g_dom[j] >= 'a' && g_dom[j] <= 'z') || (g_dom[j] >= 'A' && g_dom[j] <= 'Z') || (g_dom[j] >= '0' && g_dom[j] <= '9'))) {
            if (k < GFX_TAG_LEN - 1) { char x = g_dom[j]; if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 32); tag[k++] = x; }
            j++;
        }
        tag[k] = 0;
        int as = j, gt = j, quote = 0;
        while (gt < n) {
            char x = g_dom[gt];
            if (quote) { if (x == quote) quote = 0; }
            else if (x == '"' || x == '\'') quote = x;
            else if (x == '>') break;
            gt++;
        }
        if (gt >= n) break;
        int ae = gt;
        int self = (ae > as && g_dom[ae - 1] == '/');
        i = gt + 1;
        if (tag[0] == 0) continue;
        if (strcmp(tag, "style") == 0 || strcmp(tag, "script") == 0 || strcmp(tag, "noscript") == 0 ||
            strcmp(tag, "template") == 0 || strcmp(tag, "title") == 0) {
            char close[16];
            snprintf(close, sizeof(close), "</%s", tag);
            int q = ci_find(g_dom, g_dom_len, i, close);
            if (q < 0) i = n;
            else { int e = q; while (e < g_dom_len && g_dom[e] != '>') e++; i = e + 1; }
            continue;
        }
        if (strcmp(tag, "svg") == 0) {
            if (sp >= 2) gfx_new_node(stk[sp - 1], 1, tag, k, as, ae - as);
            int q = ci_find(g_dom, g_dom_len, i, "</svg>");
            i = q < 0 ? n : q + 6;
            continue;
        }
        if (sp >= 2 && ((strcmp(tag, "li") == 0 && strcmp(g_gtag[stk[sp - 1]], "li") == 0) ||
                        (strcmp(tag, "p") == 0 && strcmp(g_gtag[stk[sp - 1]], "p") == 0))) sp--;
        int node = gfx_new_node(stk[sp - 1], 1, tag, k, as, ae - as);
        if (node < 0) break;
        if (!self && !gfx_is_void(tag) && sp < 94) stk[sp++] = node;
    }
}

/* ── 样式计算 ───────────────────────────────────────────── */
static int gfx_align_txt(const GS *s) { return s->align_txt; }
static int gfx_fs_scale(int fs) { return fs >= 24 ? 2 : 1; }
static void gfx_style_tag_defaults(const char *tag, GS *st) {
    if (strcmp(tag, "body") == 0 || strcmp(tag, "html") == 0 || strcmp(tag, "div") == 0 || strcmp(tag, "p") == 0 ||
        strcmp(tag, "h1") == 0 || strcmp(tag, "h2") == 0 || strcmp(tag, "h3") == 0 || strcmp(tag, "h4") == 0 ||
        strcmp(tag, "h5") == 0 || strcmp(tag, "h6") == 0 || strcmp(tag, "span") == 0 || strcmp(tag, "a") == 0 ||
        strcmp(tag, "strong") == 0 || strcmp(tag, "b") == 0 || strcmp(tag, "em") == 0 || strcmp(tag, "i") == 0 ||
        strcmp(tag, "label") == 0 || strcmp(tag, "small") == 0 || strcmp(tag, "code") == 0 || strcmp(tag, "header") == 0 ||
        strcmp(tag, "nav") == 0 || strcmp(tag, "ul") == 0 || strcmp(tag, "ol") == 0 || strcmp(tag, "li") == 0 ||
        strcmp(tag, "form") == 0 || strcmp(tag, "section") == 0 || strcmp(tag, "main") == 0 || strcmp(tag, "footer") == 0 ||
        strcmp(tag, "svg") == 0 || strcmp(tag, "img") == 0 || strcmp(tag, "input") == 0 || strcmp(tag, "button") == 0 ||
        strcmp(tag, "center") == 0 || strcmp(tag, "u") == 0 || strcmp(tag, "s") == 0 || strcmp(tag, "pre") == 0 ||
        strcmp(tag, "table") == 0 || strcmp(tag, "tr") == 0 || strcmp(tag, "td") == 0 || strcmp(tag, "th") == 0) return;
}

static void gfx_compute_styles(void) {
    for (int i = 0; i < g_gn_nodes; i++) {
        GS *dst = &g_gnst[i];
        memset(dst, 0, sizeof(GS));
        if (!g_gn[i].elem) continue;
        if (i == g_gn_root) { dst->fs = 16; dst->fg = 0; dst->has_fg = 1; continue; }
        int p = g_gn[i].parent;
        if (p >= 0 && g_gn[p].elem && p != g_gn_root) {
            GS *ps = &g_gnst[p];
            dst->fg = ps->fg; dst->has_fg = 1;
            dst->fs = ps->fs ? ps->fs : 16;
            dst->bold = ps->bold;
            dst->align_txt = ps->align_txt;
            dst->nowrap = ps->nowrap;
        } else {
            dst->fg = 0x000000; dst->has_fg = 1; dst->fs = 16;
        }
        const char *tag = g_gtag[i];
        if (tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6' && tag[2] == 0) { dst->bold = 1; if (tag[1] == '1') dst->fs = 32; else if (tag[1] == '2') dst->fs = 24; }
        if (strcmp(tag, "a") == 0) { /* 链接默认色：若没有规则/继承覆盖则黑色；bing 有 CSS 指定 */ }
        /* 三档特指度：<10 标签 / 10..99 类 / >=100 id，同档按源码顺序（后写覆盖） */
        for (int pass = 0; pass < 3; pass++) {
            for (int r = 0; r < g_ngrule; r++) {
                int sp = g_grule[r].spec;
                int bucket = sp >= 100 ? 2 : (sp >= 10 ? 1 : 0);
                if (bucket != pass) continue;
                if (gfx_sel_match(g_grule[r].sel, i)) gfx_gs_merge(dst, &g_grule[r].st);
            }
        }
        if (g_gn[i].aoff >= 0) {
            char istyle[420];
            if (gfx_attr_raw(g_gn[i].aoff, g_gn[i].alen, "style", istyle, (int)sizeof(istyle))) {
                GS tmp; memset(&tmp, 0, sizeof(tmp));
                if (gfx_apply_decl(istyle, (int)strlen(istyle), &tmp) > 0) gfx_gs_merge(dst, &tmp);
            }
        }
        if (dst->fs <= 0) dst->fs = 16;
    }
}

/* ── 文本度量 ───────────────────────────────────────────── */
static int gfx_ch_w(unsigned char c, int scale) {
    if (c < 0x80) return 8 * scale;
    if ((c & 0xC0) == 0x80) return 0;
    return 16 * scale;
}
static int gfx_str_w(const char *s, int len, int scale) {
    int w = 0;
    for (int i = 0; i < len; i++) w += gfx_ch_w((unsigned char)s[i], scale);
    return w;
}
static int gfx_gv_eval(int v, int base) {
    if (v == GV_UNSET) return -1;
    if (v >= GV_PCT) return ((v - GV_PCT) * base) / 1000;
    return v;
}

/* ── 显示列表盒 ─────────────────────────────────────────── */
static int gfx_emit(int kind, int x, int y, int w, int h, const GS *st, int z, int clip) {
    if (g_ngbox >= GFX_BOX_MAX) { g_glay_err = 1; return -1; }
    if (clip) {
        if (y < 0) { h += y; y = 0; }
        if (y + h > GFX_VH) h = GFX_VH - y;
        if (x < 0) { w += x; x = 0; }
        if (x + w > W) w = W - x;
        if (w <= 0 || h <= 0) return -1;
    }
    GBox *b = &g_gbox[g_ngbox];
    memset(b, 0, sizeof(*b));
    b->x = (short)x; b->y = (short)(y + GFX_VY); b->w = (short)w; b->h = (short)h;
    b->z = (short)z; b->kind = (unsigned char)kind;
    b->img = -1; b->bgimg = -1; b->link = (short)g_glay_link;
    if (st) {
        b->bg = st->bg; b->bg2 = st->bg2; b->fg = st->fg; b->brd = st->brd;
        b->has_bg = st->has_bg; b->has_grad = st->has_grad; b->has_brd = st->has_brd; b->bg_a = st->bg_a; b->brd_a = st->brd_a;
        b->rad = st->rad; b->bw = (unsigned char)st->bw; b->align_txt = st->align_txt;
        b->pos = st->pos; b->bgi = st->bgi;
    }
    if (kind == 1 || kind == 2 || kind == 3) { b->has_bg = 0; b->has_grad = 0; b->has_brd = 0; b->bw = 0; b->rad = 0; b->bgi = 0; }
    return g_ngbox++;
}

/* ── 资源：URL 解析与图片解码槽 ──────────────────────────── */
static int gfx_abs_url(const char *raw, char *out, int cap) {
    char dec[GFX_BGI_URL + 64];
    html_entity_decode(raw, dec, sizeof(dec));
    if (!dec[0]) return 0;
    if (dec[0] == 'd' || dec[0] == 'D') return 0;   /* data: 跳过 */
    if (dec[0] == '/' && dec[1] == '/') { snprintf(out, cap, "https:%s", dec); return 1; }
    if (strncmp(dec, "http://", 7) == 0 || strncmp(dec, "https://", 8) == 0) {
        strncpy(out, dec, cap - 1); out[cap - 1] = 0;
        return 1;
    }
    url_join(g_cur_url, dec, out, cap);
    return out[0] != 0;
}
static int gfx_load_image(const char *url, int limit_w, int limit_h, int *out_w, int *out_h) {
    if (g_ngimg >= GFX_IMG_MAX) return -1;
    int slot = g_ngimg++;
    g_gimgok[slot] = 0; g_gimgw[slot] = 0; g_gimgh[slot] = 0;
    if (limit_w < 4) limit_w = 4;
    if (limit_h < 4) limit_h = 4;
    int total = 0;
    int rc = wjz_user_http_get(url, g_raw, RAW_CAP - 1, &total, 7000);
    if (rc != 0 || total <= 0) return -1;
    if (total > RAW_CAP - 1) total = RAW_CAP - 1;
    int ow = 0, oh = 0;
    if (!wjz_img_decode_rgb565((const unsigned char *)g_raw, total, limit_w, limit_h,
                               g_gimgpx[slot], GFX_IMG_PIX, &ow, &oh)) return -1;
    if (ow <= 0 || oh <= 0) return -1;
    g_gimgw[slot] = (short)ow; g_gimgh[slot] = (short)oh; g_gimgok[slot] = 1;
    *out_w = ow; *out_h = oh;
    return slot;
}
static void gfx_prefetch_imgs(void) {
    for (int i = 1; i < g_gn_nodes && g_ngimg < 4; i++) {
        if (!g_gn[i].elem || strcmp(g_gtag[i], "img") != 0) continue;
        char src[GFX_BGI_URL];
        if (!gfx_attr_raw(g_gn[i].aoff, g_gn[i].alen, "src", src, (int)sizeof(src))) continue;
        char u[GFX_BGI_URL + 96];
        if (!gfx_abs_url(src, u, (int)sizeof(u))) continue;
        GS *st = &g_gnst[i];
        int lw = 128;
        if (st->wset) { int v = gfx_gv_eval(st->w, 1024); if (v > 8 && v < 140) lw = v; }
        int ow = 0, oh = 0;
        int slot = gfx_load_image(u, lw, 128, &ow, &oh);
        if (slot >= 0) { g_gnimg[i] = (short)slot; g_gnimw[i] = (short)ow; g_gnimh[i] = (short)oh; }
    }
}
static int gfx_find_meta_image(char *out, int cap) {
    int n = g_dom_len, i = 0;
    while (i + 5 < n) {
        int q = ci_find(g_dom, n, i, "<meta");
        if (q < 0) break;
        int j = q + 5;
        char c0 = g_dom[j];
        if (!(c0 == ' ' || c0 == '\t' || c0 == '\n' || c0 == '\r' || c0 == '/')) { i = q + 5; continue; }
        int gt = j, quote = 0;
        while (gt < n && g_dom[gt] != '>') {
            char c = g_dom[gt];
            if (quote) { if (c == quote) quote = 0; }
            else if (c == '"' || c == '\'') quote = c;
            gt++;
        }
        if (gt >= n) break;
        int al = gt - j;
        char prop[48], name[48], content[400];
        prop[0] = 0; name[0] = 0; content[0] = 0;
        gfx_attr_raw(j, al, "property", prop, sizeof(prop));
        gfx_attr_raw(j, al, "name", name, sizeof(name));
        if ((strstr(prop, "og:image") == prop && prop[0]) || (strstr(name, "og:image") == name && name[0]) ||
            (strstr(name, "twitter:image") == name && name[0])) {
            if (gfx_attr_raw(j, al, "content", content, sizeof(content)) && content[0]) {
                html_entity_decode(content, out, cap);
                return out[0] != 0;
            }
        }
        i = gt + 1;
    }
    return 0;
}
/* 页面内 CSS 未给全屏定位容器设背景图时，用 <meta og:image> 作为 hero 回退（通用启发式） */
static void gfx_apply_hero(void) {
    char raw[400], u[480];
    if (!gfx_find_meta_image(raw, sizeof(raw))) return;
    if (!gfx_abs_url(raw, u, (int)sizeof(u))) return;
    int area = W * GFX_VH;
    int best = -1, bestz = 9999;
    for (int i = 0; i < g_ngbox; i++) {
        GBox *b = &g_gbox[i];
        if (b->kind != 0 || b->pos < 2) continue;
        if (b->bgimg >= 0 || b->bgi) continue;
        if ((int)b->w * b->h < area * 55 / 100) continue;
        if (b->z < bestz) { bestz = b->z; best = i; }   /* 同 z 取 DOM 最早, 让后续卡片/文字画在壁纸之上 */
    }
    if (best < 0) return;
    GBox *b = &g_gbox[best];
    int bw = b->w > 0 ? b->w : W, bh = b->h > 0 ? b->h : GFX_VH;
    int lw = 188, lh = lw * bh / bw;
    if (lh > 188) { lh = 188; lw = lh * bw / bh; }
    if (lw < 8) lw = 8;
    if (lh < 8) lh = 8;
    int ow = 0, oh = 0;
    int slot = gfx_load_image(u, lw, lh, &ow, &oh);
    if (slot >= 0) { b->bgimg = (short)slot; b->has_bg = 0; b->has_grad = 0; }
}
static void gfx_fetch_bgs(void) {
    int fetched = 0;
    for (int i = 0; i < g_ngbox && fetched < 3 && g_ngimg < GFX_IMG_MAX - 1; i++) {
        GBox *b = &g_gbox[i];
        if (b->kind != 0 || !b->bgi || b->bgimg >= 0) continue;
        if (b->w < 8 || b->h < 8) continue;
        char u[GFX_BGI_URL + 96];
        if (!gfx_abs_url(g_gbgi[b->bgi], u, (int)sizeof(u))) continue;
        int lw = 160, lh = lw * b->h / b->w;
        if (lh > 160) { lh = 160; lw = lh * b->w / b->h; }
        if (lw < 8 || lh < 8) continue;
        int ow = 0, oh = 0;
        int slot = gfx_load_image(u, lw, lh, &ow, &oh);
        if (slot >= 0) { b->bgimg = (short)slot; fetched++; }
    }
    gfx_apply_hero();
}

/* ── 链接 ───────────────────────────────────────────────── */
static int gfx_link_add(const char *href) {
    if (!href || !href[0]) return -1;
    if (href[0] == '#') return -1;
    if (ci_equal_n(href, "javascript:", 11)) return -1;
    for (int i = 0; i < g_nglink; i++) if (strcmp(g_glink_href[i], href) == 0) return i;
    if (g_nglink >= GFX_LINK_MAX) return -1;
    strncpy(g_glink_href[g_nglink], href, GFX_HREF_LEN - 1);
    g_glink_href[g_nglink][GFX_HREF_LEN - 1] = 0;
    return g_nglink++;
}
static const char *gfx_click_at(int x, int y) {
    int bestk = -1; short bestz = -9999;
    for (int i = 0; i < g_ngbox; i++) {
        GBox *b = &g_gbox[i];
        if (b->link < 0 || b->link >= g_nglink) continue;
        if (x < b->x || x >= b->x + b->w || y < b->y || y >= b->y + b->h) continue;
        if (b->z >= bestz) { bestz = b->z; bestk = i; }
    }
    if (bestk < 0) return 0;
    return g_glink_href[g_gbox[bestk].link];
}

/* ── 布局 ───────────────────────────────────────────────── */
typedef struct { int lx, ly, lh; int cx, cw; int active; } GFLine;

static int gfx_core_box(int node, int bx, int by, int bw, int availh, int fixed_h);
static int gfx_layout_block(int node, int x, int y, int w, int availh, int forced_w);
static void gfx_layout_children(int parent, int cx, int cy, int cw, int ch, int *out_bottom);
static void gfx_layout_flexrow(int node, int cx, int cy, int cw, int ch, int *out_bottom);
static void gfx_layout_abs(int node, const GS *st);
static void gfx_flow_inline_el(int node, const GS *st, GFLine *L);
static void gfx_flow_atomic(int node, const GS *st, GFLine *L);

static int gfx_disp_of(int node, const GS *st) {
    if (st->disp) return st->disp;   /* 1 block 4 flex 2 inline 3 inline-block 5 none 6 br */
    const char *t = g_gtag[node];
    if (strcmp(t, "br") == 0) return 6;
    if (strcmp(t, "span") == 0 || strcmp(t, "strong") == 0 || strcmp(t, "b") == 0 || strcmp(t, "i") == 0 ||
        strcmp(t, "em") == 0 || strcmp(t, "u") == 0 || strcmp(t, "small") == 0 || strcmp(t, "a") == 0 ||
        strcmp(t, "label") == 0 || strcmp(t, "code") == 0 || strcmp(t, "sub") == 0 || strcmp(t, "sup") == 0 ||
        strcmp(t, "font") == 0) return 2;
    if (strcmp(t, "svg") == 0 || strcmp(t, "img") == 0 || strcmp(t, "input") == 0 || strcmp(t, "button") == 0 ||
        strcmp(t, "select") == 0 || strcmp(t, "textarea") == 0) return 3;
    if (strcmp(t, "head") == 0 || strcmp(t, "meta") == 0 || strcmp(t, "link") == 0) return 5;
    return 1;
}

static int gfx_iw_depth;
static int gfx_intrinsic_w(int node, const GS *cst, int cw) {
    if (gfx_iw_depth > 5) return 0;
    gfx_iw_depth++;
    int w = 0;
    if (cst->wset && cst->w < GV_PCT && cst->w > 0) { gfx_iw_depth--; return cst->w; }
    const char *t = g_gtag[node];
    if (strcmp(t, "img") == 0) { int r = g_gnimw[node] > 0 ? g_gnimw[node] : 48; gfx_iw_depth--; return r; }
    if (strcmp(t, "svg") == 0) { gfx_iw_depth--; return 16; }
    if (strcmp(t, "input") == 0) { gfx_iw_depth--; return cw / 2 > 220 ? 220 : cw / 2; }
    int scale = gfx_fs_scale(cst->fs ? cst->fs : 16);
    for (int ci = g_gn[node].first; ci >= 0; ci = g_gn[ci].next) {
        if (!g_gn[ci].elem) { w += gfx_str_w(g_gtext + g_gn[ci].toff, g_gn[ci].tlen, scale); continue; }
        GS *cs = &g_gnst[ci];
        if (cs->hidden || gfx_disp_of(ci, cs) == 5) continue;
        if (gfx_disp_of(ci, cs) == 1) { int x = gfx_intrinsic_w(ci, cs, cw); if (x > w) w = x; }
        else w += gfx_intrinsic_w(ci, cs, cw) + cs->ml + cs->mr;
    }
    w += cst->pl + cst->pr + 2 * cst->bw;
    if (cst->mwset) { int mw = gfx_gv_eval(cst->maxw, cw); if (mw > 0 && w > mw) w = mw; }
    gfx_iw_depth--;
    return w;
}

static void gfx_text_run(int tnode, int off, int len, const GS *st, int scale, int th, int x, int linetop, int lh) {
    if (len <= 0) return;
    const char *s = g_gtext + g_gn[tnode].toff + off;
    int w = gfx_str_w(s, len, scale);
    int y = linetop + ((lh > th) ? (lh - th) / 2 : 0);
    int idx = gfx_emit(1, x, y, w, th, st, st->z, 1);
    if (idx < 0) return;
    GBox *b = &g_gbox[idx];
    b->toff = g_gn[tnode].toff + off;
    b->tlen = len;
    b->fs = (unsigned char)scale;
    b->fg = st->fg;
    b->align_txt = st->align_txt;
}

static void gfx_flow_text_node(int tnode, const GS *st, GFLine *L) {
    int scale = gfx_fs_scale(st->fs ? st->fs : 16);
    int th = scale >= 2 ? 32 : 16;
    const char *s = g_gtext + g_gn[tnode].toff;
    int len = g_gn[tnode].tlen;
    if (len <= 0) return;
    if (len > 3000) len = 3000;
    if (L->lh < th) L->lh = th;
    /* 居中：整段单行且放得下时居中；放不下走普通换行 */
    if (st->align_txt == 2) {
        int tw = gfx_str_w(s, len, scale);
        if (tw <= L->cw && L->lx <= L->cx) {
            int x = L->cx + (L->cw - tw) / 2;
            gfx_text_run(tnode, 0, len, st, scale, th, x, L->ly, L->lh);
            L->lx = L->cx + L->cw;
            return;
        }
    }
    int run_s = 0, run_x = L->lx, i = 0;
    while (i < len) {
        unsigned char c = (unsigned char)s[i];
        int cw_ch = gfx_ch_w(c, scale);
        int cl = 1;
        if (c >= 0xF0) cl = 4; else if (c >= 0xE0) cl = 3; else if (c >= 0xC0) cl = 2;
        if (!st->nowrap && cw_ch > 0 && L->lx + cw_ch > L->cx + L->cw && L->lx > L->cx) {
            gfx_text_run(tnode, run_s, i - run_s, st, scale, th, run_x, L->ly, L->lh);
            L->ly += L->lh > 0 ? L->lh : th;
            L->lx = L->cx; L->lh = th;
            run_s = i; run_x = L->lx;
        }
        L->lx += cw_ch;
        i += cl;
        if (i > len) i = len;
    }
    if (i > run_s) gfx_text_run(tnode, run_s, i - run_s, st, scale, th, run_x, L->ly, L->lh);
}

static void gfx_icon_for_svg(int node, int *kind) {
    *kind = 0;
    for (int a = g_gn[node].parent; a > 0; a = g_gn[a].parent) {
        if (!g_gn[a].elem) continue;
        char cls[GFX_CLS_LEN], aria[48];
        gfx_attr_raw(g_gn[a].aoff, g_gn[a].alen, "class", cls, sizeof(cls));
        gfx_attr_raw(g_gn[a].aoff, g_gn[a].alen, "aria-label", aria, sizeof(aria));
        if (strstr(cls, "logo") || strcmp(g_gid[a], "logo") == 0) { *kind = 4; return; }
        if (sel_class_has(cls, "mic") || sel_class_has(cls, "voice") || strstr(cls, "mic")) { *kind = 2; return; }
        if (sel_class_has(cls, "camera") || sel_class_has(cls, "visualsearch")) { *kind = 3; return; }
        if (sel_class_has(cls, "search") || strcmp(g_gid[a], "search_icon") == 0 || strstr(aria, "搜索") || sel_class_has(cls, "sbi")) { *kind = 1; return; }
    }
}
static int gfx_placeholder_text(int node, char *out, int cap, unsigned *rgb, int *has_st) {
    out[0] = 0;
    char ph[120];
    if (gfx_attr_raw(g_gn[node].aoff, g_gn[node].alen, "placeholder", ph, sizeof(ph)) && ph[0]) { snprintf(out, cap, "%s", ph); *has_st = 1; return 1; }
    for (int a = g_gn[node].parent; a > 0; a = g_gn[a].parent) {
        if (!g_gn[a].elem) continue;
        char aria[120];
        if (gfx_attr_raw(g_gn[a].aoff, g_gn[a].alen, "aria-label", aria, sizeof(aria)) && aria[0]) {
            char cls[GFX_CLS_LEN];
            gfx_attr_raw(g_gn[a].aoff, g_gn[a].alen, "class", cls, sizeof(cls));
            if (sel_class_has(cls, "sb_form_c") || sel_class_has(cls, "sbox") || strcmp(g_gid[a], "sb_form_c") == 0) { snprintf(out, cap, "%s", aria); *has_st = 1; return 1; }
        }
    }
    (void)rgb;
    return 0;
}

/* 行内原子盒（img / input / svg / 其它 inline-block） */
static void gfx_flow_atomic(int node, const GS *st, GFLine *L) {
    const char *t = g_gtag[node];
    int w = 0, h = 0;
    if (strcmp(t, "img") == 0) {
        if (g_gnimg[node] < 0) return;   /* 未取到图片：不占位 */
        w = g_gnimw[node] > 0 ? g_gnimw[node] : 48;
        h = g_gnimh[node] > 0 ? g_gnimh[node] : 48;
        if (st->wset) { int v = gfx_gv_eval(st->w, L->cw); if (v > 0) w = v; }
        else if (st->hset) { int v = gfx_gv_eval(st->h, GFX_VH); if (v > 0) { w = v * g_gnimw[node] / (g_gnimh[node] > 0 ? g_gnimh[node] : 1); } }
        if (st->hset) { int v = gfx_gv_eval(st->h, GFX_VH); if (v > 0) h = v; }
        if (w > L->cw) { h = h * L->cw / (w > 0 ? w : 1); w = L->cw; }
        if (w < 2 || h < 2) return;
        if (L->lx + w > L->cx + L->cw && L->lx > L->cx) { L->ly += L->lh > 0 ? L->lh : 20; L->lx = L->cx; L->lh = 0; }
        if (L->lh < h) L->lh = h;
        int idx = gfx_emit(2, L->lx, L->ly, w, h, st, st->z, 1);
        if (idx >= 0) { g_gbox[idx].img = g_gnimg[node]; g_gbox[idx].fg = st->fg; g_gbox[idx].has_bg = 1; g_gbox[idx].bg = 0xF1F5F9u; }
        L->lx += w + st->mr;
        return;
    }
    if (strcmp(t, "svg") == 0) {
        int ik = 0;
        gfx_icon_for_svg(node, &ik);
        if (ik == 0) return;
        w = 18; h = 18;
        if (st->wset) { int v = gfx_gv_eval(st->w, L->cw); if (v > 4 && v < 120) w = v; }
        if (st->hset) { int v = gfx_gv_eval(st->h, 52); if (v > 4 && v < 120) h = v; }
        if (L->lx + w > L->cx + L->cw && L->lx > L->cx) { L->ly += L->lh > 0 ? L->lh : 20; L->lx = L->cx; L->lh = 0; }
        if (L->lh < h) L->lh = h;
        int idx = gfx_emit(3, L->lx, L->ly, w, h, st, st->z, 1);
        if (idx >= 0) {
            GBox *b = &g_gbox[idx];
            b->icon = (unsigned char)ik;
            unsigned fg = st->has_fg ? st->fg : 0x444444u;
            if (ik == 4) b->fg = 0xFFFFFFu; else b->fg = fg;
        }
        L->lx += w + st->mr;
        return;
    }
    if (strcmp(t, "input") == 0) {
        char ty[24];
        ty[0] = 0;
        gfx_attr_raw(g_gn[node].aoff, g_gn[node].alen, "type", ty, sizeof(ty));
        if (ci_equal_n(ty, "hidden", 6)) return;
        if (ci_equal_n(ty, "submit", 6) || ci_equal_n(ty, "button", 6)) {
            /* 提交按钮：极简小方块省略（bing 的 sb_form_go 为 0 宽隐藏） */
            if (!st->wset && !st->hset) return;
        }
        w = 220; h = 20 + st->pt + st->pb;
        if (w > L->cw) w = L->cw;
        if (st->wset) { int v = gfx_gv_eval(st->w, L->cw); if (v > 0) w = v; }
        if (st->hset) { int v = gfx_gv_eval(st->h, GFX_VH); if (v > 0) h = v; }
        if (st->minh && h < st->minh) h = st->minh;
        if (st->maxh && h > st->maxh) h = st->maxh;
        if (w > L->cw) w = L->cw;
        if (w < 2) return;
        if (L->lx + w > L->cx + L->cw && L->lx > L->cx) { L->ly += L->lh > 0 ? L->lh : 20; L->lx = L->cx; L->lh = 0; }
        if (L->lh < h) L->lh = h;
        int idx = gfx_emit(0, L->lx, L->ly, w, h, st, st->z, 1);
        if (idx >= 0) {
            GBox *b = &g_gbox[idx];
            b->link = -1;
            /* 占位文字 */
            char ph[120]; unsigned prgb = 0x767676u; int hs = 0;
            if (gfx_placeholder_text(node, ph, sizeof(ph), &prgb, &hs) && ph[0]) {
                int pl = st->pl > 0 ? st->pl : 12;
                int tw = gfx_str_w(ph, (int)strlen(ph), 1);
                int ty2 = L->ly + (h - 16) / 2;
                int ti = gfx_emit(1, L->lx + pl, ty2, tw, 16, 0, st->z, 1);
                if (ti >= 0) {
                    GBox *tb = &g_gbox[ti];
                    tb->link = -1;
                    tb->fg = prgb; tb->fs = 1;
                    tb->toff = g_gtext_len;
                    tb->tlen = (int)strlen(ph);
                    if (g_gtext_len + tb->tlen < GFX_TEXT_CAP - 4) {
                        memcpy(g_gtext + g_gtext_len, ph, (unsigned long)tb->tlen);
                        g_gtext_len += tb->tlen;
                    } else tb->tlen = 0;
                }
            }
        }
        L->lx += w + st->mr;
        return;
    }
    /* 其它 inline-block（li.scope / div / button / label 块等）：按块布局、宽度取自身/固有宽度 */
    w = st->wset ? gfx_gv_eval(st->w, L->cw) : gfx_intrinsic_w(node, st, L->cw);
    if (w <= 0) w = 8;
    if (w > L->cw) w = L->cw;
    if (L->lx + w > L->cx + L->cw && L->lx > L->cx) { L->ly += L->lh > 0 ? L->lh : 20; L->lx = L->cx; L->lh = 0; }
    int b0 = g_ngbox;
    int bot = gfx_layout_block(node, L->lx, L->ly, w, 0, w);
    int bh = bot - L->ly - st->mb;
    if (bh <= 0) { g_ngbox = b0; return; }
    if (L->lh < bh) L->lh = bh;
    L->lx += w + st->mr;
}

static void gfx_flow_inline_el(int node, const GS *st, GFLine *L) {
    int save_link = g_glay_link;
    const char *t = g_gtag[node];
    if (strcmp(t, "a") == 0) {
        char href[GFX_HREF_LEN], dec[GFX_HREF_LEN];
        if (gfx_attr_raw(g_gn[node].aoff, g_gn[node].alen, "href", href, sizeof(href)) && href[0]) {
            html_entity_decode(href, dec, sizeof(dec));
            int id = gfx_link_add(dec);
            if (id >= 0) g_glay_link = id;
        }
    }
    for (int ci = g_gn[node].first; ci >= 0; ci = g_gn[ci].next) {
        if (!g_gn[ci].elem) {
            gfx_flow_text_node(ci, st, L);
            continue;
        }
        GS *cs = &g_gnst[ci];
        if (cs->hidden) continue;
        int d = gfx_disp_of(ci, cs);
        if (d == 5) continue;
        if (d == 6) { L->ly += L->lh > 0 ? L->lh : 20; L->lx = L->cx; L->lh = 0; continue; }
        if (cs->pos == 2 || cs->pos == 3) { gfx_layout_abs(ci, cs); continue; }
        if (d == 2) gfx_flow_inline_el(ci, cs, L);
        else gfx_flow_atomic(ci, cs, L);
    }
    g_glay_link = save_link;
}

static void gfx_layout_children(int parent, int cx, int cy, int cw, int ch, int *out_bottom) {
    int cur_y = cy;
    GFLine L;
    L.lx = cx; L.ly = cy; L.lh = 0; L.cx = cx; L.cw = cw; L.active = 0;
    for (int ci = g_gn[parent].first; ci >= 0; ci = g_gn[ci].next) {
        if (g_ngbox >= GFX_BOX_MAX - 4) break;
        if (!g_gn[ci].elem) {
            const GS *pst = &g_gnst[parent];
            if (pst->hidden) continue;
            if (!L.active) { L.active = 1; L.ly = cur_y; L.lx = cx; L.lh = 0; }
            gfx_flow_text_node(ci, pst, &L);
            continue;
        }
        GS *cst = &g_gnst[ci];
        if (cst->hidden) continue;
        int disp = gfx_disp_of(ci, cst);
        if (disp == 5) continue;
        if (cst->pos == 2 || cst->pos == 3) { gfx_layout_abs(ci, cst); continue; }
        if (disp == 6) {
            if (L.active) { L.ly += L.lh > 0 ? L.lh : 20; L.lx = cx; L.lh = 0; }
            else cur_y += 8;
            continue;
        }
        if (disp == 1 || disp == 4) {
            if (L.active) { cur_y = L.ly + (L.lh > 0 ? L.lh : 20); L.active = 0; }
            cur_y = gfx_layout_block(ci, cx, cur_y, cw, ch - (cur_y - cy), 0);
            continue;
        }
        if (!L.active) { L.active = 1; L.ly = cur_y; L.lx = cx; L.lh = 0; }
        if (disp == 2) gfx_flow_inline_el(ci, cst, &L);
        else gfx_flow_atomic(ci, cst, &L);
    }
    if (L.active) cur_y = L.ly + (L.lh > 0 ? L.lh : 20);
    *out_bottom = cur_y;
}

static int gfx_core_box(int node, int bx, int by, int bw, int availh, int fixed_h) {
    GS *st = &g_gnst[node];
    int bwl = st->bw;
    int cx = bx + st->pl + bwl, cy = by + st->pt + bwl;
    int cw = bw - st->pl - st->pr - 2 * bwl; if (cw < 1) cw = 1;
    int pin = (by < GFX_VH && by + 1 > 0 && bx + bw > 0 && bx < W);
    int pi = -1;
    if (pin) {
        pi = gfx_emit(0, bx, by, bw, 1, st, st->z, 0);
        if (pi >= 0) g_gbox[pi].h = 1;
    }
    g_nbx[node] = (short)bx; g_nby[node] = (short)by; g_nbw[node] = (short)bw;
    /* 固定高度先按 min-height/max-height 夹紧, 再用夹紧后的高度作为子元素可用高度
     * (否则 height:100% + max-height:52px 的容器会把子元素按未夹紧高度撑开) */
    int hfix = fixed_h;
    if (hfix > 0) {
        if (st->minh && hfix < st->minh) hfix = st->minh;
        if (st->maxh && hfix > st->maxh) hfix = st->maxh;
    }
    g_nbh[node] = (short)(hfix > 0 ? hfix : 0); g_nlaid[node] = 1;
    int defh = hfix > 0 ? hfix - st->pt - st->pb - 2 * bwl : 0;
    if (defh < 0) defh = 0;
    int cbottom;
    if (st->disp == 4 && st->fdir == 0) gfx_layout_flexrow(node, cx, cy, cw, defh, &cbottom);
    else gfx_layout_children(node, cx, cy, cw, defh, &cbottom);
    int h;
    if (hfix > 0) h = hfix;
    else {
        h = cbottom - by + st->pb + bwl;
        if (st->minh && h < st->minh) h = st->minh;
        if (st->maxh && h > st->maxh) h = st->maxh;
    }
    if (h < 0) h = 0;
    g_nbh[node] = (short)h;
    if (pi >= 0) {
        int yy = by, hh = h, xx = bx, ww = bw;
        if (yy < 0) { hh += yy; yy = 0; }
        if (yy + hh > GFX_VH) hh = GFX_VH - yy;
        if (xx < 0) { ww += xx; xx = 0; }
        if (xx + ww > W) ww = W - xx;
        if (hh <= 0 || ww <= 0) g_gbox[pi].kind = 255;
        else { g_gbox[pi].x = (short)xx; g_gbox[pi].y = (short)(yy + GFX_VY); g_gbox[pi].w = (short)ww; g_gbox[pi].h = (short)hh; }
    }
    return h;
}

static int gfx_layout_block(int node, int x, int y, int w, int availh, int forced_w) {
    GS *st = &g_gnst[node];
    if (st->hidden) return y;
    int ml = st->ml, mr = st->mr, mt = st->mt, mb = st->mb;
    int mlauto = (ml < -10000), mrauto = (mr < -10000);
    if (ml < -10000) ml = 0;
    if (mr < -10000) mr = 0;
    if (mt < -10000) mt = 0;
    if (mb < -10000) mb = 0;
    int bx = x + ml, bw;
    if (forced_w > 0) { bw = forced_w; ml = 0; mr = 0; }
    else {
        if (st->wset) { int v = gfx_gv_eval(st->w, w); bw = v > 0 ? v : w - ml - mr; }
        else bw = w - ml - mr;
        if (st->mwset) { int mw = gfx_gv_eval(st->maxw, w); if (mw > 0 && bw > mw) bw = mw; }
        if (mlauto && mrauto && st->wset && bw < w) bx = x + (w - bw) / 2;
    }
    if (bw < 1) bw = 1;
    int by = y + mt;
    int fixed_h = 0;
    if (st->hset) {
        if (st->h < GV_PCT && st->h > 0) fixed_h = st->h;
        else if (availh > 0) { int v = gfx_gv_eval(st->h, availh); if (v > 0) fixed_h = v; }
    }
    int h = gfx_core_box(node, bx, by, bw, availh > mt ? availh - mt : 0, fixed_h);
    return by + h + mb;
}

static void gfx_layout_flexrow(int node, int cx, int cy, int cw, int ch, int *out_bottom) {
    GS *st = &g_gnst[node];
    int gap = st->gap;
    int kids[48], ws[48], n = 0;
    for (int ci = g_gn[node].first; ci >= 0 && n < 48; ci = g_gn[ci].next) {
        if (!g_gn[ci].elem) continue;
        GS *cst = &g_gnst[ci];
        if (cst->hidden || gfx_disp_of(ci, cst) == 5) continue;
        if (cst->pos == 2 || cst->pos == 3) { gfx_layout_abs(ci, cst); continue; }
        int w;
        if (cst->wset) { w = gfx_gv_eval(cst->w, cw); if (w < 0) w = 0; }
        else w = gfx_intrinsic_w(ci, cst, cw);
        if (cst->mwset) { int mw = gfx_gv_eval(cst->maxw, cw); if (mw > 0 && w > mw) w = mw; }
        if (w < 0) w = 0;
        kids[n] = ci; ws[n] = w; n++;
    }
    int fixed = gap * (n > 1 ? n - 1 : 0), ngrow = 0;
    for (int k = 0; k < n; k++) {
        GS *cst = &g_gnst[kids[k]];
        fixed += ws[k] + cst->ml + cst->mr;
        if (cst->grow) ngrow++;
    }
    int rem = cw - fixed, added = 0;
    if (ngrow > 0 && rem > 0) {
        int each = rem / ngrow;
        for (int k = 0; k < n; k++) if (g_gnst[kids[k]].grow) { ws[k] += each; added += each; }
    }
    int total = fixed + added;
    int xcur = cx;
    if (st->just == 1) xcur = cx + (cw - total) / 2;
    else if (st->just == 2) xcur = cx + cw - total;
    int extra = (st->just == 3 && n > 1 && cw > total) ? (cw - total) / (n - 1) : 0;
    int maxh = 0;
    for (int k = 0; k < n; k++) {
        GS *cst = &g_gnst[kids[k]];
        xcur += cst->ml;
        int bot = gfx_layout_block(kids[k], xcur, cy, ws[k] > 0 ? ws[k] : 1, ch, ws[k] > 0 ? ws[k] : 1);
        if (bot - cy > maxh) maxh = bot - cy;
        xcur += ws[k] + cst->mr + gap + extra;
    }
    *out_bottom = cy + maxh;
}

static void gfx_layout_abs(int node, const GS *st) {
    int s_mt = st->mt, s_mb = st->mb, s_ml = st->ml, s_mr = st->mr;
    if (s_mt < -10000) s_mt = 0;
    if (s_mb < -10000) s_mb = 0;
    if (s_ml < -10000) s_ml = 0;
    if (s_mr < -10000) s_mr = 0;
    int rx = 0, ry = 0, rw = W, rh = GFX_VH;
    if (st->pos == 2) {
        for (int a = g_gn[node].parent; a > 0; a = g_gn[a].parent) {
            if (g_gnst[a].pos != 0 && g_nlaid[a] && g_nbw[a] > 0) {
                rx = g_nbx[a]; ry = g_nby[a]; rw = g_nbw[a]; rh = g_nbh[a] > 0 ? g_nbh[a] : GFX_VH;
                break;
            }
        }
    }
    int l = st->lset ? gfx_gv_eval(st->left, rw) : GV_UNSET;
    int r = st->rset ? gfx_gv_eval(st->right, rw) : GV_UNSET;
    int tp = st->tset ? gfx_gv_eval(st->top, rh) : GV_UNSET;
    int bt = st->bset ? gfx_gv_eval(st->bottom, rh) : GV_UNSET;
    int defw = rw;
    int w;
    if (st->wset) w = gfx_gv_eval(st->w, defw);
    else if (l != GV_UNSET && r != GV_UNSET) w = rw - l - r - s_ml - s_mr;
    else w = gfx_intrinsic_w(node, st, rw);
    if (st->mwset) { int mw = gfx_gv_eval(st->maxw, defw); if (mw > 0 && w > mw) w = mw; }
    if (w < 1) w = 1;
    int x;
    if (l != GV_UNSET && r != GV_UNSET) x = rx + l + s_ml + (st->wset ? (rw - l - r - w) / 2 : 0);
    else if (l != GV_UNSET) x = rx + l + s_ml;
    else if (r != GV_UNSET) x = rx + rw - r - s_mr - w;
    else x = rx + s_ml;
    int fixed_h = 0;
    if (st->hset) {
        if (st->h < GV_PCT && st->h > 0) fixed_h = st->h;
        else { int v = gfx_gv_eval(st->h, rh); if (v > 0) fixed_h = v; }
    }
    else if (tp != GV_UNSET && bt != GV_UNSET) {
        fixed_h = rh - tp - bt - s_mt - s_mb;
        if (fixed_h < 1) fixed_h = 1;
    }
    int y;
    if (tp != GV_UNSET) y = ry + tp + s_mt;
    else if (bt != GV_UNSET && fixed_h > 0) y = ry + rh - bt - fixed_h - s_mb;
    else y = ry + s_mt;
    if (strcmp(g_gtag[node], "svg") == 0) {
        int ik = 0;
        gfx_icon_for_svg(node, &ik);
        if (ik) {
            int ih = fixed_h > 0 ? fixed_h : 24;
            if (ih > 64) ih = 64;
            if (w > 64) w = 64;
            if (st->maxh && ih > st->maxh) ih = st->maxh;
            if (st->maxw && st->mwset) { int mw = gfx_gv_eval(st->maxw, rw); if (mw > 0 && w > mw) w = mw; }
            int idx = gfx_emit(3, x, y, w, ih, st, st->z, 1);
            if (idx >= 0) {
                GBox *b = &g_gbox[idx];
                b->icon = (unsigned char)ik;
                unsigned fg = st->has_fg ? st->fg : 0x444444u;
                if (ik == 4) b->fg = 0xFFFFFFu; else b->fg = fg;
            }
            return;
        }
    }
    int b0 = g_ngbox;
    int h = gfx_core_box(node, x, y, w, rh - (tp != GV_UNSET ? tp : 0), fixed_h);
    if (tp == GV_UNSET && bt != GV_UNSET && fixed_h <= 0) {
        int newy = ry + rh - bt - h - s_mb;
        int dy = newy - y;
        if (dy != 0) {
            for (int k = b0; k < g_ngbox; k++) g_gbox[k].y = (short)(g_gbox[k].y + dy);
        }
    }
}

static void gfx_layout_page(void) {
    int html = -1, body = -1;
    for (int i = 1; i < g_gn_nodes; i++) {
        if (!g_gn[i].elem) continue;
        if (strcmp(g_gtag[i], "html") == 0 && html < 0) html = i;
        if (strcmp(g_gtag[i], "body") == 0 && body < 0) body = i;
    }
    /* 底层背景（html / body） */
    int bgowner = -1;
    if (html > 0 && (g_gnst[html].has_bg || g_gnst[html].has_grad)) bgowner = html;
    if (body > 0 && (g_gnst[body].has_bg || g_gnst[body].has_grad)) bgowner = body;
    if (bgowner > 0) {
        GS *bst = &g_gnst[bgowner];
        int pi = gfx_emit(0, 0, 0, W, GFX_VH, 0, -9, 0);
        if (pi >= 0) {
            GBox *b = &g_gbox[pi];
            b->has_bg = bst->has_bg; b->bg = bst->bg; b->bg_a = bst->bg_a;
            b->has_grad = bst->has_grad; b->bg2 = bst->bg2;
            b->link = -1;
        }
    }
    if (body > 0) {
        g_gnst[body].disp = 1;
        gfx_layout_block(body, 0, 0, W, GFX_VH, 0);
    } else {
        int cy = 0;
        gfx_layout_children(g_gn_root, 0, 0, W, GFX_VH, &cy);
    }
}

/* ── 绘制 ───────────────────────────────────────────────── */
static void gfx_paint_text(GBox *b) {
    int len = b->tlen;
    if (len <= 0 || b->toff < 0 || b->toff >= g_gtext_len) return;
    if (b->toff + len > g_gtext_len) len = g_gtext_len - b->toff;
    if (b->w <= 0) return;
    char buf[300];
    int scale = b->fs >= 2 ? 2 : 1;
    int i = 0;
    while (i < len) {
        int n = len - i; if (n > 255) n = 255;
        while (n > 0 && b->toff + i + n < g_gtext_len && ((unsigned char)g_gtext[b->toff + i + n] & 0xC0) == 0x80) n--;
        if (n <= 0) break;
        memcpy(buf, g_gtext + b->toff + i, (unsigned long)n); buf[n] = 0;
        wjz_ui_text_tr(b->x, b->y, buf, scale, b->fg);
        i += n;
    }
}
static void gfx_paint_icon(GBox *b) {
    int x = b->x, y = b->y, w = b->w, h = b->h;
    unsigned c = b->fg;
    int k = b->icon;
    if (w > 64 || h > 64) return;   /* 异常巨大的图标盒不绘制, 避免误识别产生杂乱点阵 */
    if (w < 4 || h < 4) return;
    if (k == 1) {           /* 放大镜：圆盘 + 斜柄 */
        int r = (w < h ? w : h) * 32 / 100;
        if (r < 3) r = 3;
        int ccx = x + (w * 42) / 100, ccy = y + (h * 42) / 100;
        wjz_ui_rrect_fill(ccx - r, ccy - r, r * 2, r * 2, r, c);
        int th = r * 55 / 100; if (th < 2) th = 2;
        for (int t = 0; t < 100; t += 6) {
            int px = ccx + r * 70 / 100 + ((w - 2 - (ccx + r * 70 / 100)) * t) / 100;
            int py = ccy + r * 70 / 100 + ((h - 2 - (ccy + r * 70 / 100)) * t) / 100;
            wjz_ui_rrect_fill(px, py, th, th, th / 2, c);
        }
    } else if (k == 2) {    /* 麦克风：胶囊 + 支架 */
        int bw = w * 36 / 100; if (bw < 4) bw = 4;
        int bx = x + (w - bw) / 2;
        int by = y + (h * 8) / 100;
        int bh = (h * 56) / 100;
        wjz_ui_rrect_fill(bx, by, bw, bh, bw / 2, c);
        int sx = x + w / 2 - 1;
        wjz_ui_fill(sx, by + bh, 3, (h * 14) / 100, c);
        int bbw = w * 52 / 100;
        wjz_ui_fill(x + (w - bbw) / 2, y + (h * 86) / 100, bbw, 2, c);
    } else if (k == 3) {    /* 相机：圆角矩形 + 镜头点 */
        wjz_ui_rrect_fill(x, y + h / 5, w, h * 3 / 5, 4, c);
        wjz_ui_rrect_fill(x + w / 2 - h / 6, y + h / 2 - h / 6, h / 3, h / 3, h / 6, 0xFFFFFFu);
    } else if (k == 4) {    /* 微软四色方块 logo（4 个色块，与页面 CSS 中 .squares 的 fill 对应） */
        int s = w / 2 - 1; if (s < 2) s = 2;
        wjz_ui_fill(x, y, s, s, 0xF26522u);
        wjz_ui_fill(x + w - s, y, s, s, 0x8DC63Fu);
        wjz_ui_fill(x, y + h - s, s, s, 0x00AEEFu);
        wjz_ui_fill(x + w - s, y + h - s, s, s, 0xFFC20Eu);
    }
}
static void gfx_paint_box(GBox *b) {
    int x = b->x, y = b->y, w = b->w, h = b->h, r = b->rad;
    int bw = b->bw;
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (bw > 0 && b->has_brd && b->brd_a == 255 && !b->has_bg && !b->has_grad && b->bgimg < 0) {
        unsigned c = b->brd;
        if (bw > h / 2) bw = h / 2;
        if (bw > w / 2) bw = w / 2;
        if (bw < 1) bw = 1;
        wjz_ui_fill(x, y, w, bw, c);
        wjz_ui_fill(x, y + h - bw, w, bw, c);
        wjz_ui_fill(x, y + bw, bw, h - 2 * bw, c);
        wjz_ui_fill(x + w - bw, y + bw, bw, h - 2 * bw, c);
        return;
    }
    int inner_bw = (b->has_brd && bw > 0) ? bw : 0;
    int ix = x + inner_bw, iy = y + inner_bw, iw = w - 2 * inner_bw, ih = h - 2 * inner_bw;
    if (inner_bw > 0 && b->brd_a == 255 && !(b->has_bg && b->bg_a == 255) && !b->has_grad && b->bgimg < 0) {
        /* 细边框环 */
        unsigned c = b->brd;
        wjz_ui_fill(x, y, w, inner_bw, c);
        wjz_ui_fill(x, y + h - inner_bw, w, inner_bw, c);
        wjz_ui_fill(x, y + inner_bw, inner_bw, h - 2 * inner_bw, c);
        wjz_ui_fill(x + w - inner_bw, y + inner_bw, inner_bw, h - 2 * inner_bw, c);
    } else if (inner_bw > 0 && b->brd_a == 255) {
        wjz_ui_rrect_fill(x, y, w, h, r, b->brd);
    } else if (inner_bw > 0 && b->brd_a < 255) {
        wjz_ui_rrect_blend(x, y, w, h, r, b->brd, b->brd_a);
    }
    if (iw <= 0 || ih <= 0) return;
    int ir = r - inner_bw; if (ir < 0) ir = 0;
    if (b->has_grad) {
        if (ir > 0) wjz_ui_rrect_grad(ix, iy, iw, ih, ir, b->bg, b->bg2);
        else wjz_ui_rrect_grad(ix, iy, iw, ih, 0, b->bg, b->bg2);
    } else if (b->has_bg) {
        if (b->bg_a >= 250) {
            if (ir > 0) wjz_ui_rrect_fill(ix, iy, iw, ih, ir, b->bg);
            else wjz_ui_fill(ix, iy, iw, ih, b->bg);
        } else if (b->bg_a > 0) {
            wjz_ui_rrect_blend(ix, iy, iw, ih, ir, b->bg, b->bg_a);
        }
    }
    if (b->bgimg >= 0 && g_gimgok[b->bgimg]) {
        int dw = iw, dh = ih;
        if (b->has_bg || b->has_grad) { dw = iw; dh = ih; }
        wjz_ui_img(ix, iy, dw, dh, g_gimgw[b->bgimg], g_gimgh[b->bgimg], g_gimgpx[b->bgimg], 0);
    }
}

static void gfx_paint(void) {
    static short order[GFX_BOX_MAX];
    int n = g_ngbox;
    if (n > GFX_BOX_MAX) n = GFX_BOX_MAX;
    for (int i = 0; i < n; i++) order[i] = (short)i;
    for (int i = 1; i < n; i++) {
        short v = order[i]; int j = i - 1;
        while (j >= 0 && g_gbox[order[j]].z > g_gbox[v].z) { order[j + 1] = order[j]; j--; }
        order[j + 1] = v;
    }
    for (int k = 0; k < n; k++) {
        GBox *b = &g_gbox[order[k]];
        if (b->kind == 255 || b->w <= 0 || b->h <= 0) continue;
        if (b->kind == 1) { gfx_paint_text(b); continue; }
        if (b->kind == 2) {
            if (b->img >= 0 && b->img < GFX_IMG_MAX && g_gimgok[b->img]) {
                if (b->has_bg) { wjz_ui_fill(b->x, b->y, b->w, b->h, b->bg); }
                wjz_ui_img(b->x, b->y, b->w, b->h, g_gimgw[b->img], g_gimgh[b->img], g_gimgpx[b->img], 0);
            }
            continue;
        }
        if (b->kind == 3) { gfx_paint_icon(b); continue; }
        gfx_paint_box(b);
    }
}

/* ── 入口：从 g_dom 构建图形化显示列表 ─────────────────── */
static int gfx_css_hint_bytes(const char *h, int n) {
    int total = 0, i = 0;
    while (i + 6 < n) {
        if (h[i] == '<' && ci_equal_n(h + i + 1, "style", 5)) {
            int j = i + 6;
            while (j < n && h[j] != '>') j++;
            int k = ci_find(h, n, j + 1, "</style>");
            if (k > 0) { total += k - (j + 1); i = k + 8; continue; }
            break;
        }
        i++;
    }
    return total;
}

static void gfx_collect_css(void) {
    g_gcss_len = 0; g_gbgi_n = 0; g_gvar_cnt = 0;
    g_gcss[0] = 0;
    int n = g_dom_len;
    /* 1) 外部样式表（最多 3 张） */
    int nlink = 0, i = 0;
    while (i + 6 < n && nlink < 3) {
        if (g_dom[i] == '<' && ci_equal_n(g_dom + i + 1, "link", 4)) {
            char c5 = g_dom[i + 5];
            if (!(c5 == ' ' || c5 == '\t' || c5 == '\n' || c5 == '\r' || c5 == '/')) { i++; continue; }
            int gt = i + 5, quote = 0;
            while (gt < n && g_dom[gt] != '>') { char c = g_dom[gt]; if (quote) { if (c == quote) quote = 0; } else if (c == '"' || c == '\'') quote = c; gt++; }
            if (gt >= n) break;
            int al = gt - (i + 5);
            char rel[40], href[240], dec[240];
            rel[0] = 0; href[0] = 0;
            gfx_attr_raw(i + 5, al, "rel", rel, sizeof(rel));
            int hr = gfx_attr_raw(i + 5, al, "href", href, sizeof(href));
            int rl = (int)strlen(rel);
            for (int k = 0; k < rl; k++) if (rel[k] >= 'A' && rel[k] <= 'Z') rel[k] = (char)(rel[k] - 'A' + 32);
            if (hr && href[0] && strstr(rel, "stylesheet") && g_gcss_len + 64 < GFX_CSS_CAP) {
                html_entity_decode(href, dec, sizeof(dec));
                char u[MAX_URL * 2];
                gfx_abs_url(dec, u, (int)sizeof(u));
                if (u[0] && g_ngimg == 0) {
                    int cn = 0;
                    int rc = wjz_user_http_get(u, g_gcss_http, (int)sizeof(g_gcss_http) - 1, &cn, 4000);
                    if (rc == 0 && cn > 0) {
                        if (cn > (int)sizeof(g_gcss_http) - 1) cn = (int)sizeof(g_gcss_http) - 1;
                        if (cn > GFX_CSS_CAP - g_gcss_len - 2) cn = GFX_CSS_CAP - g_gcss_len - 2;
                        if (cn > 0) { memcpy(g_gcss + g_gcss_len, g_gcss_http, (unsigned long)cn); g_gcss_len += cn; g_gcss[g_gcss_len++] = '\n'; nlink++; }
                    }
                }
            }
            i = gt + 1;
            continue;
        }
        i++;
    }
    /* 2) 内联 <style> 块 */
    i = 0;
    while (i + 7 < n) {
        if (g_dom[i] == '<' && ci_equal_n(g_dom + i + 1, "style", 5)) {
            char c6 = g_dom[i + 6];
            if (!(c6 == ' ' || c6 == '>' || c6 == '\t' || c6 == '\r' || c6 == '\n' || c6 == '/')) { i++; continue; }
            int j = i + 6;
            while (j < n && g_dom[j] != '>') j++;
            int cs = j + 1;
            int k = ci_find(g_dom, n, cs, "</style>");
            if (k < 0) break;
            int len = k - cs;
            if (len > 0 && g_gcss_len + len + 2 < GFX_CSS_CAP) {
                memcpy(g_gcss + g_gcss_len, g_dom + cs, (unsigned long)len);
                g_gcss_len += len;
                g_gcss[g_gcss_len++] = '\n';
            }
            i = k + 8;
            continue;
        }
        i++;
    }
    g_gcss[g_gcss_len] = 0;
}

static int gfx_try_build(void) {
    g_gfx_on = 0;
    g_ngrule = 0; g_ngbox = 0; g_nglink = 0; g_ngimg = 0; g_glay_err = 0; g_glay_link = -1;
    gfx_collect_css();
    if (g_gcss_len < 2048) return 0;
    gfx_collect_vars();
    gfx_parse_css_text(g_gcss, g_gcss_len, 0);
    if (g_ngrule < 25) return 0;
    gfx_build_tree();
    gfx_compute_styles();
    /* z-index 继承: 自身 z=0 的后代沿用已定位祖先的层叠层级 (扁平显示列表下模拟层叠上下文) */
    for (int i = 1; i < g_gn_nodes; i++) {
        if (!g_gn[i].elem || g_gnst[i].z != 0) continue;
        int pa = g_gn[i].parent;
        if (pa > 0 && g_gnst[pa].z != 0) g_gnst[i].z = g_gnst[pa].z;
    }
    for (int i = 0; i < GFX_MAX_NODES; i++) { g_gnimg[i] = -1; g_gnimw[i] = 0; g_gnimh[i] = 0; g_nlaid[i] = 0; }
    gfx_prefetch_imgs();
    gfx_layout_page();
    gfx_fetch_bgs();
    g_gfx_on = 1;
    return 1;
}

/* @@APPEND@@ */
