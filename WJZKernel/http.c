/*
 * http.c — 极简 HTTP/1.0 客户端
 *
 * 支持 http:// 和 https:// (内置 TLS 1.2), 处理 Content-Length 和
 * chunked 两种正文长度, 跟随最多 3 次跳转。
 */

#include "WJZKernel.h"
#include "net.h"
#include "tls.h"
#include <stdint.h>
#include <string.h>

#define RAW_MAX (512 * 1024)
static const char H_UA[] = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";
static const char H_LANG[] = "zh-CN,zh;q=0.9,en;q=0.8";

extern void serial_putc(char c);
static void http_dbgip(const char *tag, uint32_t ip) {
    char ips[32];
    WJZKernel_net_ip_to_str(ip, ips, (int)sizeof(ips));
    while (*tag) serial_putc(*tag++);
    for (char *p = ips; *p; p++) serial_putc(*p);
    serial_putc('\n');
}
static void http_dbgstr(const char *s) { while (*s) serial_putc(*s++); }

static char g_raw[RAW_MAX];
static int  g_last_status;
static int  g_last_redirect;   /* 跟随跳转链路里最后一个 3xx 状态码; 0 = 无跳转 */
static char g_last_err[96];
static int  g_last_h2;         /* 最近一次顶层请求是否真正通过 HTTP/2 取回（HTTP/1.1 回退为 0） */

int WJZKernel_http_last_status(void) {
    return g_last_status;
}

int WJZKernel_http_last_redirect(void) {
    return g_last_redirect;
}

void WJZKernel_http_last_err(char *dst, int max) {
    if (!dst || max <= 0) return;
    strncpy(dst, g_last_err, (size_t)(max - 1));
    dst[max - 1] = 0;
}

static void set_err(char *err, int max, const char *msg) {
    if (!err || max <= 0) return;
    strncpy(err, msg, (size_t)(max - 1));
    err[max - 1] = 0;
    strncpy(g_last_err, msg, sizeof(g_last_err) - 1);
    g_last_err[sizeof(g_last_err) - 1] = 0;
}

static int ci_equal_n(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
    }
    return 1;
}

static int ci_find(const char *hay, const char *needle) {
    int n = (int)strlen(needle);
    for (const char *p = hay; *p; p++)
        if (ci_equal_n(p, needle, n)) return (int)(p - hay);
    return -1;
}

/* "http://host[:port]/path" → host / port / path；https 走 TLS */
static int parse_url(const char *url, char *host, int host_max,
                     uint16_t *port, char *path, int path_max, int *use_tls) {
    const char *p = url;
    *use_tls = 0;
    if (ci_equal_n(p, "http://", 7)) p += 7;
    else if (ci_equal_n(p, "https://", 8)) { p += 8; *use_tls = 1; }
    else if (ci_find(url, "://") >= 0) return -1;

    const char *slash = strchr(p, '/');
    const char *host_end = slash ? slash : p + strlen(p);
    const char *colon = NULL;
    for (const char *q = p; q < host_end; q++)
        if (*q == ':') colon = q;

    int hl = (int)((colon ? colon : host_end) - p);
    if (hl <= 0 || hl >= host_max) return -1;
    memcpy(host, p, (size_t)hl);
    host[hl] = 0;

    *port = *use_tls ? 443 : 80;
    if (colon) {
        int v = 0;
        for (const char *q = colon + 1; q < host_end; q++) {
            if (*q < '0' || *q > '9') return -1;
            v = v * 10 + (*q - '0');
        }
        if (v <= 0 || v > 65535) return -1;
        *port = (uint16_t)v;
    }

    const char *pp = slash ? slash : "/";
    int pl = (int)strlen(pp);
    if (pl >= path_max) return -1;
    memcpy(path, pp, (size_t)pl + 1);
    return 0;
}

static int header_value_int(const char *hdrs, int hlen, const char *name) {
    /* 简化: 在头部里找 "\n名字:" 后的数字 */
    for (int i = 0; i + 1 < hlen; i++) {
        if (hdrs[i] != '\n') continue;
        int j = i + 1;
        while (j < hlen && (hdrs[j] == ' ' || hdrs[j] == '\t')) j++;
        int n = (int)strlen(name);
        if (j + n < hlen && ci_equal_n(hdrs + j, name, n) && hdrs[j + n] == ':') {
            j += n + 1;
            while (j < hlen && (hdrs[j] == ' ' || hdrs[j] == '\t')) j++;
            int v = 0;
            while (j < hlen && hdrs[j] >= '0' && hdrs[j] <= '9') {
                v = v * 10 + (hdrs[j] - '0');
                j++;
            }
            return v;
        }
    }
    return -1;
}

static int header_has(const char *hdrs, int hlen, const char *name,
                      const char *value_part) {
    for (int i = 0; i + 1 < hlen; i++) {
        if (hdrs[i] != '\n') continue;
        int j = i + 1;
        while (j < hlen && (hdrs[j] == ' ' || hdrs[j] == '\t')) j++;
        int n = (int)strlen(name);
        if (j + n < hlen && ci_equal_n(hdrs + j, name, n) && hdrs[j + n] == ':') {
            j += n + 1;
            int k = j;
            while (k < hlen && hdrs[k] != '\n') k++;
            if (ci_find(hdrs + j, value_part) >= 0 &&
                ci_find(hdrs + j, value_part) < k - j)
                return 1;
        }
    }
    return 0;
}

static int chunked_decode(char *body, int len) {
    int in = 0, out = 0;
    while (in < len) {
        int size = 0, digits = 0;
        while (in < len) {
            char c = body[in];
            int v;
            if (c >= '0' && c <= '9') v = c - '0';
            else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
            else break;
            size = size * 16 + v;
            in++;
            digits++;
        }
        if (!digits) break;
        while (in < len && body[in] != '\n') in++;
        in++;
        if (size == 0) break;
        if (in < 0 || in >= len) break;              /* 块头后面啥也没有 */
        if (size > len - in) size = len - in;
        if (in != out) memmove(body + out, body + in, (size_t)size);
        out += size;
        in += size;
        while (in < len && body[in] != '\n') in++;   /* 块尾 CRLF */
        in++;
    }
    return out;
}


/* ═══════════════════════════════════════════════════════════════
 *  HTTP/2 最小客户端 (TLS ALPN h2, 单流 h1 请求, HPACK 静态/动态解码)
 * ═══════════════════════════════════════════════════════════════ */
extern int WJZKernel_tls_alpn_h2(void);
extern void WJZKernel_tls_set_offer_h2(int on);
static uint8_t g_h2rx[65536];
static uint8_t g_h2hdr[8192];
static uint8_t g_h2body[RAW_MAX];
static char g_h2err[96];

static void h2_put_len(uint8_t *p, int len) { p[0]=(uint8_t)(len>>16); p[1]=(uint8_t)(len>>8); p[2]=(uint8_t)len; }
static int h2_send_frame(int type, int flags, int stream, const uint8_t *payload, int plen) {
    uint8_t h[9]; h2_put_len(h, plen); h[3]=(uint8_t)type; h[4]=(uint8_t)flags;
    h[5]=(uint8_t)((stream>>24)&0x7f); h[6]=(uint8_t)(stream>>16); h[7]=(uint8_t)(stream>>8); h[8]=(uint8_t)stream;
    if (WJZKernel_tls_write(h, 9) != 0) return -1;
    if (plen > 0 && WJZKernel_tls_write(payload, plen) != 0) return -1;
    return 0;
}
static int hpack_int(const uint8_t *b, int len, int *pos, int prefix, int *out) {
    if (*pos >= len) return -1;
    int mask = (1 << prefix) - 1;
    int v = b[(*pos)++] & mask;
    if (v < mask) { *out = v; return 0; }
    int m = 0;
    while (*pos < len) { uint8_t c = b[(*pos)++]; v += (c & 0x7f) << m; m += 7; if (!(c & 0x80)) break; }
    *out = v; return 0;
}
static const uint32_t huff_code[257] = {
    0x1ff8, 0x7fffd8, 0xfffffe2, 0xfffffe3, 0xfffffe4, 0xfffffe5, 0xfffffe6, 0xfffffe7,
    0xfffffe8, 0xffffea, 0x3ffffffc, 0xfffffe9, 0xfffffea, 0x3ffffffd, 0xfffffeb, 0xfffffec,
    0xfffffed, 0xfffffee, 0xfffffef, 0xffffff0, 0xffffff1, 0xffffff2, 0x3ffffffe, 0xffffff3,
    0xffffff4, 0xffffff5, 0xffffff6, 0xffffff7, 0xffffff8, 0xffffff9, 0xffffffa, 0xffffffb,
    0x14, 0x3f8, 0x3f9, 0xffa, 0x1ff9, 0x15, 0xf8, 0x7fa,
    0x3fa, 0x3fb, 0xf9, 0x7fb, 0xfa, 0x16, 0x17, 0x18,
    0x0, 0x1, 0x2, 0x19, 0x1a, 0x1b, 0x1c, 0x1d,
    0x1e, 0x1f, 0x5c, 0xfb, 0x7ffc, 0x20, 0xffb, 0x3fc,
    0x1ffa, 0x21, 0x5d, 0x5e, 0x5f, 0x60, 0x61, 0x62,
    0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a,
    0x6b, 0x6c, 0x6d, 0x6e, 0x6f, 0x70, 0x71, 0x72,
    0xfc, 0x73, 0xfd, 0x1ffb, 0x7fff0, 0x1ffc, 0x3ffc, 0x22,
    0x7ffd, 0x3, 0x23, 0x4, 0x24, 0x5, 0x25, 0x26,
    0x27, 0x6, 0x74, 0x75, 0x28, 0x29, 0x2a, 0x7,
    0x2b, 0x76, 0x2c, 0x8, 0x9, 0x2d, 0x77, 0x78,
    0x79, 0x7a, 0x7b, 0x7ffe, 0x7fc, 0x3ffd, 0x1ffd, 0xffffffc,
    0xfffe6, 0x3fffd2, 0xfffe7, 0xfffe8, 0x3fffd3, 0x3fffd4, 0x3fffd5, 0x7fffd9,
    0x3fffd6, 0x7fffda, 0x7fffdb, 0x7fffdc, 0x7fffdd, 0x7fffde, 0xffffeb, 0x7fffdf,
    0xffffec, 0xffffed, 0x3fffd7, 0x7fffe0, 0xffffee, 0x7fffe1, 0x7fffe2, 0x7fffe3,
    0x7fffe4, 0x1fffdc, 0x3fffd8, 0x7fffe5, 0x3fffd9, 0x7fffe6, 0x7fffe7, 0xffffef,
    0x3fffda, 0x1fffdd, 0xfffe9, 0x3fffdb, 0x3fffdc, 0x7fffe8, 0x7fffe9, 0x1fffde,
    0x7fffea, 0x3fffdd, 0x3fffde, 0xfffff0, 0x1fffdf, 0x3fffdf, 0x7fffeb, 0x7fffec,
    0x1fffe0, 0x1fffe1, 0x3fffe0, 0x1fffe2, 0x7fffed, 0x3fffe1, 0x7fffee, 0x7fffef,
    0xfffea, 0x3fffe2, 0x3fffe3, 0x3fffe4, 0x7ffff0, 0x3fffe5, 0x3fffe6, 0x7ffff1,
    0x3ffffe0, 0x3ffffe1, 0xfffeb, 0x7fff1, 0x3fffe7, 0x7ffff2, 0x3fffe8, 0x1ffffec,
    0x3ffffe2, 0x3ffffe3, 0x3ffffe4, 0x7ffffde, 0x7ffffdf, 0x3ffffe5, 0xfffff1, 0x1ffffed,
    0x7fff2, 0x1fffe3, 0x3ffffe6, 0x7ffffe0, 0x7ffffe1, 0x3ffffe7, 0x7ffffe2, 0xfffff2,
    0x1fffe4, 0x1fffe5, 0x3ffffe8, 0x3ffffe9, 0xffffffd, 0x7ffffe3, 0x7ffffe4, 0x7ffffe5,
    0xfffec, 0xfffff3, 0xfffed, 0x1fffe6, 0x3fffe9, 0x1fffe7, 0x1fffe8, 0x7ffff3,
    0x3fffea, 0x3fffeb, 0x1ffffee, 0x1ffffef, 0xfffff4, 0xfffff5, 0x3ffffea, 0x7ffff4,
    0x3ffffeb, 0x7ffffe6, 0x3ffffec, 0x3ffffed, 0x7ffffe7, 0x7ffffe8, 0x7ffffe9, 0x7ffffea,
    0x7ffffeb, 0xffffffe, 0x7ffffec, 0x7ffffed, 0x7ffffee, 0x7ffffef, 0x7fffff0, 0x3ffffee,
    0x3fffffff,
};
static const uint8_t huff_len[257] = {
    13, 23, 28, 28, 28, 28, 28, 28, 28, 24, 30, 28, 28, 30, 28, 28,
    28, 28, 28, 28, 28, 28, 30, 28, 28, 28, 28, 28, 28, 28, 28, 28,
    6, 10, 10, 12, 13, 6, 8, 11, 10, 10, 8, 11, 8, 6, 6, 6,
    5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 7, 8, 15, 6, 12, 10,
    13, 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7,
    7, 7, 7, 7, 7, 7, 7, 7, 8, 7, 8, 13, 19, 13, 14, 6,
    15, 5, 6, 5, 6, 5, 6, 6, 6, 5, 7, 7, 6, 6, 6, 5,
    6, 7, 6, 5, 5, 6, 7, 7, 7, 7, 7, 15, 11, 14, 13, 28,
    20, 22, 20, 20, 22, 22, 22, 23, 22, 23, 23, 23, 23, 23, 24, 23,
    24, 24, 22, 23, 24, 23, 23, 23, 23, 21, 22, 23, 22, 23, 23, 24,
    22, 21, 20, 22, 22, 23, 23, 21, 23, 22, 22, 24, 21, 22, 23, 23,
    21, 21, 22, 21, 23, 22, 23, 23, 20, 22, 22, 22, 23, 22, 22, 23,
    26, 26, 20, 19, 22, 23, 22, 25, 26, 26, 26, 27, 27, 26, 24, 25,
    19, 21, 26, 27, 27, 26, 27, 24, 21, 21, 26, 26, 28, 27, 27, 27,
    20, 24, 20, 21, 22, 21, 21, 23, 22, 22, 25, 25, 24, 24, 26, 23,
    26, 27, 26, 26, 27, 27, 27, 27, 27, 28, 27, 27, 27, 27, 27, 26,
    30,
};

static int16_t huff_ch[600][2];
static int16_t huff_sy[600];
static int huff_ready = 0;
static void huff_init(void) {
    if (huff_ready) return;
    for (int i = 0; i < 600; i++) { huff_ch[i][0] = -1; huff_ch[i][1] = -1; huff_sy[i] = -1; }
    int nodes = 1;
    for (int i = 0; i < 257; i++) {
        int node = 0;
        for (int b = (int)huff_len[i] - 1; b >= 0; b--) {
            int bit = (huff_code[i] >> b) & 1;
            if (huff_ch[node][bit] < 0) { huff_ch[node][bit] = (int16_t)nodes; nodes++; }
            node = huff_ch[node][bit];
        }
        huff_sy[node] = (int16_t)i;
    }
    huff_ready = 1;
}
static int huff_decode(const uint8_t *src, int slen, char *out, int cap) {
    huff_init();
    int node = 0, op = 0;
    for (int i = 0; i < slen; i++) {
        for (int bit = 7; bit >= 0; bit--) {
            int b = (src[i] >> bit) & 1;
            int nx = huff_ch[node][b];
            if (nx < 0) return -1;
            node = nx;
            int sym = huff_sy[node];
            if (sym >= 0) {
                if (sym == 256) return -1;
                if (op < cap - 1) out[op++] = (char)sym;
                node = 0;
            }
        }
    }
    out[op] = 0;
    /* 结尾最多 7 位 1 的填充，未到达 EOS 叶即合法 */
    return op;
}
static const char *h2_st_name[62] = {
    "",
    ":authority",
    ":method",
    ":method",
    ":path",
    ":path",
    ":scheme",
    ":scheme",
    ":status",
    ":status",
    ":status",
    ":status",
    ":status",
    ":status",
    ":status",
    "accept-charset",
    "accept-encoding",
    "accept-language",
    "accept-ranges",
    "accept",
    "access-control-allow-origin",
    "age",
    "allow",
    "authorization",
    "cache-control",
    "content-disposition",
    "content-encoding",
    "content-language",
    "content-length",
    "content-location",
    "content-range",
    "content-type",
    "cookie",
    "date",
    "etag",
    "expect",
    "expires",
    "from",
    "host",
    "if-match",
    "if-modified-since",
    "if-none-match",
    "if-range",
    "if-unmodified-since",
    "last-modified",
    "link",
    "location",
    "max-forwards",
    "proxy-authenticate",
    "proxy-authorization",
    "range",
    "referer",
    "refresh",
    "retry-after",
    "server",
    "set-cookie",
    "strict-transport-security",
    "transfer-encoding",
    "user-agent",
    "vary",
    "via",
    "www-authenticate",
};
static const char *h2_st_val[62] = {
    "",
    "",
    "GET",
    "POST",
    "/",
    "/index.html",
    "http",
    "https",
    "200",
    "204",
    "206",
    "304",
    "400",
    "404",
    "500",
    "",
    "gzip, deflate",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
};

static int hpack_str(const uint8_t *b, int len, int *pos, char *out, int cap) {
    if (*pos >= len) return -1;
    int huff = (b[*pos] & 0x80) != 0;
    int sl = 0;
    if (hpack_int(b, len, pos, 7, &sl) != 0 || sl < 0 || *pos + sl > len) return -1;
    if (out && cap > 0) out[0] = 0;
    if (huff) {
        int r = huff_decode(b + *pos, sl, out ? out : (char[1]){0}, out ? cap : 1);
        *pos += sl;
        return r < 0 ? -1 : 0;
    }
    int cp = sl < cap - 1 ? sl : cap - 1;
    if (out && cap > 0) { memcpy(out, b + *pos, (size_t)cp); out[cp] = 0; }
    *pos += sl; return 0;
}
#define H2D_MAX 64
static char h2d_name[H2D_MAX][64];
static char h2d_val[H2D_MAX][256];
static int  h2d_size[H2D_MAX];
static int  h2d_n, h2d_total, h2d_cap;
static void h2d_reset(void) { h2d_n = 0; h2d_total = 0; h2d_cap = 4096; }
static void h2d_evict_to(int cap) {
    while (h2d_n > 0 && h2d_total > cap) { h2d_n--; h2d_total -= h2d_size[h2d_n]; }
}
static void h2d_add(const char *name, const char *val) {
    int nl = (int)strlen(name), vl = (int)strlen(val);
    int sz = nl + vl + 32;
    if (sz > h2d_cap) { h2d_n = 0; h2d_total = 0; return; }
    while (h2d_n > 0 && h2d_total + sz > h2d_cap) { h2d_n--; h2d_total -= h2d_size[h2d_n]; }
    if (h2d_n >= H2D_MAX) { h2d_n = H2D_MAX - 1; }
    if (h2d_n > 0) {
        memmove(h2d_name[1], h2d_name[0], (size_t)h2d_n * sizeof(h2d_name[0]));
        memmove(h2d_val[1], h2d_val[0], (size_t)h2d_n * sizeof(h2d_val[0]));
        memmove(h2d_size + 1, h2d_size, (size_t)h2d_n * sizeof(h2d_size[0]));
    }
    int nc = nl < 63 ? nl : 63; int vc = vl < 255 ? vl : 255;
    memcpy(h2d_name[0], name, (size_t)nc); h2d_name[0][nc] = 0;
    memcpy(h2d_val[0], val, (size_t)vc); h2d_val[0][vc] = 0;
    h2d_size[0] = nc + vc + 32;
    h2d_n++; h2d_total += h2d_size[0];
}
static int h2_lookup(int idx, char *name, int ncap, char *val, int vcap) {
    if (idx <= 0) return -1;
    if (idx <= 61) {
        if (name && ncap > 0) { strncpy(name, h2_st_name[idx], (size_t)ncap - 1); name[ncap - 1] = 0; }
        if (val && vcap > 0) { strncpy(val, h2_st_val[idx], (size_t)vcap - 1); val[vcap - 1] = 0; }
        return 0;
    }
    int di = idx - 62;
    if (di < 0 || di >= h2d_n) return -1;
    if (name && ncap > 0) { strncpy(name, h2d_name[di], (size_t)ncap - 1); name[ncap - 1] = 0; }
    if (val && vcap > 0) { strncpy(val, h2d_val[di], (size_t)vcap - 1); val[vcap - 1] = 0; }
    return 0;
}
static int h2_name_is(const char *a, const char *b) {
    while (*a && *b) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}
static void h2_header(const char *name, const char *val, int *status, char *loc, int loccap) {
    if (!name || !name[0]) return;
    if (strcmp(name, ":status") == 0) { if (val[0]) *status = atoi(val); }
    else if (h2_name_is(name, "location") && loc && loc[0] == 0 && loccap > 1) {
        strncpy(loc, val, (size_t)loccap - 1); loc[loccap - 1] = 0;
    }
}
static void h2_hpack_headers(const uint8_t *b, int len, int *status, char *loc, int loccap) {
    int pos = 0;
    while (pos < len) {
        uint8_t c = b[pos];
        char name[128]; char val[768];
        name[0] = 0; val[0] = 0;
        if (c & 0x80) {
            int idx = 0; if (hpack_int(b, len, &pos, 7, &idx) != 0) break;
            if (h2_lookup(idx, name, (int)sizeof(name), val, (int)sizeof(val)) == 0)
                h2_header(name, val, status, loc, loccap);
        } else if (c & 0x40) {
            int idx = 0; if (hpack_int(b, len, &pos, 6, &idx) != 0) break;
            if (idx == 0) { if (hpack_str(b, len, &pos, name, (int)sizeof(name)) != 0) break; }
            else if (h2_lookup(idx, name, (int)sizeof(name), NULL, 0) != 0) break;
            if (hpack_str(b, len, &pos, val, (int)sizeof(val)) != 0) break;
            h2d_add(name, val);
            h2_header(name, val, status, loc, loccap);
        } else if (c & 0x20) {
            int sz = 0; if (hpack_int(b, len, &pos, 5, &sz) != 0) break;
            h2d_cap = sz; if (h2d_cap < 0) h2d_cap = 0; h2d_evict_to(h2d_cap);
        } else {
            int idx = 0; if (hpack_int(b, len, &pos, 4, &idx) != 0) break;
            if (idx == 0) { if (hpack_str(b, len, &pos, name, (int)sizeof(name)) != 0) break; }
            else if (h2_lookup(idx, name, (int)sizeof(name), NULL, 0) != 0) break;
            if (hpack_str(b, len, &pos, val, (int)sizeof(val)) != 0) break;
            h2_header(name, val, status, loc, loccap);
        }
    }
}
static int http2_fetch(const char *host, int port, const char *path, int tmo_ms) {
    static const char preface[] = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";
    h2d_reset();
    if (WJZKernel_tls_write(preface, 24) != 0) { snprintf(g_h2err,sizeof(g_h2err),"idle"); return -1; }
    if (h2_send_frame(4, 0, 0, NULL, 0) != 0) return -1; /* SETTINGS */
    uint8_t wu[4] = {0x00, 0x10, 0x00, 0x00};
    h2_send_frame(8, 0, 0, wu, 4);                     /* conn WINDOW_UPDATE +1MB */
    uint8_t hb[1536]; int hn = 0;
    hb[hn++] = 0x82; /* :method GET */
    hb[hn++] = 0x87; /* :scheme https */
    if (path[0] == '/' && path[1] == 0) hb[hn++] = 0x84;
    else {
        int pl = (int)strlen(path); if (pl > 700) pl = 700;
        hb[hn++] = 0x04; hb[hn++] = (uint8_t)pl; memcpy(hb + hn, path, (size_t)pl); hn += pl;
    }
    char auth[160];
    if (port == 443) snprintf(auth, sizeof(auth), "%s", host);
    else snprintf(auth, sizeof(auth), "%s:%d", host, port);
    int al = (int)strlen(auth);
    hb[hn++] = 0x01; hb[hn++] = (uint8_t)al; memcpy(hb + hn, auth, (size_t)al); hn += al;
    {
        const char *un = "user-agent"; int ul = (int)strlen(H_UA);
        hb[hn++] = 0x00; hb[hn++] = 10; memcpy(hb + hn, un, 10); hn += 10;
        hb[hn++] = (uint8_t)ul; memcpy(hb + hn, H_UA, (size_t)ul); hn += ul;
        const char *ln = "accept-language"; int ll = (int)strlen(H_LANG);
        hb[hn++] = 0x00; hb[hn++] = 15; memcpy(hb + hn, ln, 15); hn += 15;
        hb[hn++] = (uint8_t)ll; memcpy(hb + hn, H_LANG, (size_t)ll); hn += ll;
    }
    if (h2_send_frame(1, 0x05, 1, hb, hn) != 0) { snprintf(g_h2err,sizeof(g_h2err),"idle"); return -1; } /* HEADERS END_STREAM|END_HEADERS */

    int rx = 0, status = 0, done = 0, body_len = 0;
    char loc[512]; loc[0] = 0;
    int hdr_stream = 0;
    for (int loops = 0; loops < 2000 && !done; loops++) {
        {
            int n = WJZKernel_tls_read(g_h2rx + rx, (int)sizeof(g_h2rx) - rx);
            if (n <= 0) { snprintf(g_h2err,sizeof(g_h2err),"tlsread n=%d rx=%d", n, rx); return -1; }
            rx += n;
        }
        while (rx >= 9) {
            int flen = (g_h2rx[0] << 16) | (g_h2rx[1] << 8) | g_h2rx[2];
            if (flen < 0 || 9 + flen > (int)sizeof(g_h2rx)) { snprintf(g_h2err,sizeof(g_h2err),"flen %d rx %d", flen, rx); return -1; }
            if (rx < 9 + flen) break;
            int ft = g_h2rx[3], ff = g_h2rx[4];
            int sid = ((g_h2rx[5] & 0x7f) << 24) | (g_h2rx[6] << 16) | (g_h2rx[7] << 8) | g_h2rx[8];
            const uint8_t *pl = g_h2rx + 9;
            if (ft == 4) { if (!(ff & 1)) h2_send_frame(4, 1, 0, NULL, 0); }
            else if (ft == 6 && flen >= 8) { h2_send_frame(6, 1, 0, pl, 8); }
            else if (ft == 1 || ft == 9) {
                if (sid == 1) {
                    int off = 0;
                    if (ft == 1 && (ff & 0x08)) off = pl[0] + 1; /* padding */
                    if (ft == 1 && (ff & 0x20)) off += 5;        /* priority */
                    if (off < flen && hdr_stream + (flen - off) <= (int)sizeof(g_h2hdr)) {
                        memcpy(g_h2hdr + hdr_stream, pl + off, (size_t)(flen - off)); hdr_stream += flen - off;
                    }
                    if (ff & 0x04) { h2_hpack_headers(g_h2hdr, hdr_stream, &status, loc, (int)sizeof(loc)); hdr_stream = 0; }
                    if (ft == 1 && (ff & 0x01)) done = 1;
                }
            } else if (ft == 0 && sid == 1) {
                if (body_len + flen < (int)sizeof(g_h2body)) {
                    memcpy(g_h2body + body_len, pl, (size_t)flen); body_len += flen;
                }
                uint8_t inc[4] = {(uint8_t)(flen>>24),(uint8_t)(flen>>16),(uint8_t)(flen>>8),(uint8_t)flen};
                h2_send_frame(8, 0, 0, inc, 4);
                h2_send_frame(8, 0, 1, inc, 4);
                if (ff & 0x01) done = 1;
            } else if (ft == 3) { snprintf(g_h2err,sizeof(g_h2err),"rst sid=%d", sid); return -1; }
            else if (ft == 7) { snprintf(g_h2err,sizeof(g_h2err),"goaway sid=%d", sid); done = 1; }
            if (flen > 0) memmove(g_h2rx, g_h2rx + 9 + flen, (size_t)(rx - 9 - flen));
            rx -= 9 + flen;
        }
    }
    if (status == 0) { snprintf(g_h2err,sizeof(g_h2err),"nostatus done=%d bl=%d", done, body_len); return -1; }
    int off = snprintf(g_raw, 512, "HTTP/1.1 %d HTTP2\r\nContent-Length: %d\r\n", status, body_len);
    if (loc[0]) off += snprintf(g_raw + off, (size_t)(512 - off), "Location: %s\r\n", loc);
    off += snprintf(g_raw + off, (size_t)(512 - off), "\r\n");
    if (body_len > (int)sizeof(g_raw) - off - 1) body_len = (int)sizeof(g_raw) - off - 1;
    memcpy(g_raw + off, g_h2body, (size_t)body_len);
    int total = off + body_len;
    g_raw[total] = 0;
    return total;
}

static int http_once_t(const char *url, char *out, int out_max, int *out_len,
                       char *err, int err_max, int tmo_ms) {
    if (tmo_ms < 500) tmo_ms = 500;
    if (tmo_ms > 10000) tmo_ms = 10000;
    int recv_tmo = tmo_ms < 3000 ? tmo_ms : 3000;
    char host[128];
    char path[512];
    uint16_t port;
    int use_tls = 0;
    if (parse_url(url, host, sizeof(host), &port, path, sizeof(path), &use_tls) != 0) {
        set_err(err, err_max, "网址格式不对 (只支持 http:// 或 https://)");
        return -1;
    }

    uint32_t ip;
    if (WJZKernel_net_resolve(host, &ip, tmo_ms < 4000 ? tmo_ms : 4000) != 0) {
        set_err(err, err_max, "域名解析失败");
        return -1;
    }

    http_dbgip("[http] resolve -> ", ip);
    if (WJZKernel_net_tcp_connect(ip, port, tmo_ms) != 0) {
        set_err(err, err_max, "连接服务器失败");
        return -1;
    }

    if (use_tls) {
        WJZKernel_tls_set_debug(0);
        if (WJZKernel_tls_open(host) != 0) {
            const char *te = WJZKernel_tls_last_error();
            WJZKernel_net_tcp_close();
            if (te && te[0]) set_err(err, err_max, te);
            else set_err(err, err_max, "TLS 握手失败 (可能是网站要求太新的加密)");
            return -1;
        }
    }

    int total = 0;
    int h2_mode = (use_tls && WJZKernel_tls_alpn_h2());
    if (h2_mode) {
        http_dbgstr("[http2] ALPN h2 协商成功，开始 HTTP/2 帧读取\n");
        g_h2err[0] = 0;
        total = http2_fetch(host, (int)port, path, tmo_ms);
        WJZKernel_tls_close();
        WJZKernel_net_tcp_close();
        if (total <= 0) {
            g_last_h2 = 0;
            http_dbgstr("[http2] 失败: ");
            http_dbgstr(g_h2err[0] ? g_h2err : "无响应");
            http_dbgstr("\n[http2] 新连接回退 HTTP/1.1\n");
            /* HTTP/2 协商/响应失败: 新连接关闭 ALPN 回退到 HTTP/1.1，不伪装 h2 成功 */
            WJZKernel_tls_set_offer_h2(0);
            int r1 = http_once_t(url, out, out_max, out_len, err, err_max, tmo_ms);
            WJZKernel_tls_set_offer_h2(1);
            return r1;
        }
        http_dbgstr("[http2] HTTP/2 响应成功\n");
        g_last_h2 = 1;
        g_raw[total] = 0;
        goto have_raw;
    }

    char hosthdr[160];
    if ((!use_tls && port == 80) || (use_tls && port == 443))
        snprintf(hosthdr, sizeof(hosthdr), "%s", host);
    else
        snprintf(hosthdr, sizeof(hosthdr), "%s:%u", host, (unsigned)port);

    char req[1024];
    int rn = snprintf(req, sizeof(req),
        "GET %s HTTP/1.0\r\n"
        "Host: %s\r\n"
        "User-Agent: %s\r\n"
        "Accept: text/html,application/xhtml+xml,text/plain,*/*\r\n"
        "Accept-Language: %s\r\n"
        "Accept-Encoding: identity\r\n"
        "Connection: close\r\n\r\n",
        path, hosthdr, H_UA, H_LANG);
    if (rn <= 0 || rn >= (int)sizeof(req)) {
        WJZKernel_net_tcp_close();
        set_err(err, err_max, "请求太长");
        return -1;
    }
    if (use_tls) {
        if (WJZKernel_tls_write(req, rn) != 0) {
            WJZKernel_tls_close();
            WJZKernel_net_tcp_close();
            set_err(err, err_max, "发送请求失败");
            return -1;
        }
    } else if (WJZKernel_net_tcp_send(req, rn, tmo_ms) != 0) {
        WJZKernel_net_tcp_close();
        set_err(err, err_max, "发送请求失败");
        return -1;
    }

    int idle = 0;
    for (;;) {
        int space = (int)sizeof(g_raw) - 1 - total;
        if (space <= 0) break;
        if (use_tls) {
            int n = WJZKernel_tls_read(g_raw + total, space);
            if (n > 0) { total += n; idle = 0; continue; }
            break;
        }
        int n = WJZKernel_net_tcp_recv(g_raw + total, space, recv_tmo);
        if (n > 0) { total += n; idle = 0; continue; }
        if (n < 0) break;
        idle += recv_tmo;
        if (idle >= recv_tmo * 3) break;
    }
    if (use_tls) WJZKernel_tls_close();
    WJZKernel_net_tcp_close();
    g_raw[total] = 0;
have_raw:

    if (total <= 0) {
        set_err(err, err_max, "服务器没有返回内容");
        return -1;
    }

    /* 状态行 */
    int status = 0;
    if (strncmp(g_raw, "HTTP/", 5) != 0) {
        set_err(err, err_max, "这不是 HTTP 响应");
        return -1;
    }
    for (const char *p = g_raw; *p && *p != ' '; p++) {}
    {
        const char *p = strchr(g_raw, ' ');
        if (p) status = atoi(p + 1);
    }
    g_last_status = status;

    char *hdr_end = strstr(g_raw, "\r\n\r\n");
    int hlen, body_off;
    if (hdr_end) { body_off = (int)(hdr_end - g_raw) + 4; hlen = body_off; }
    else { body_off = total; hlen = total; }

    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
        /* 找 Location */
        g_last_redirect = status;
        char loc[512];
        loc[0] = 0;
        for (int i = 0; i + 1 < hlen; i++) {
            if (g_raw[i] != '\n') continue;
            int j = i + 1;
            while (j < hlen && (g_raw[j] == ' ' || g_raw[j] == '\t')) j++;
            if (j + 9 < hlen && ci_equal_n(g_raw + j, "Location:", 9)) {
                j += 9;
                while (j < hlen && (g_raw[j] == ' ' || g_raw[j] == '\t')) j++;
                int k = 0;
                while (j < hlen && g_raw[j] != '\r' && g_raw[j] != '\n' &&
                       k < (int)sizeof(loc) - 1)
                    loc[k++] = g_raw[j++];
                loc[k] = 0;
                break;
            }
        }
        if (!loc[0]) {
            set_err(err, err_max, "跳转响应里没有地址");
            return -1;
        }
        const char *scheme = use_tls ? "https" : "http";
        if (ci_equal_n(loc, "http://", 7) || ci_equal_n(loc, "https://", 8)) {
            return http_once_t(loc, out, out_max, out_len, err, err_max, tmo_ms);
        }
        /* 相对 / 协议相对地址: 拼回同一个主机 */
        char next[640];
        if (loc[0] == '/' && loc[1] == '/')
            snprintf(next, sizeof(next), "%s:%s", scheme, loc);
        else if (loc[0] == '/') {
            /* 相对地址必须把端口带回去(非默认端口，如 8080)，否则会连到默认端口 */
            if ((!use_tls && port != 80) || (use_tls && port != 443))
                snprintf(next, sizeof(next), "%s://%s:%u%s", scheme, host, (unsigned)port, loc);
            else
                snprintf(next, sizeof(next), "%s://%s%s", scheme, host, loc);
        } else {
            if ((!use_tls && port != 80) || (use_tls && port != 443))
                snprintf(next, sizeof(next), "%s://%s:%u/%s", scheme, host, (unsigned)port, loc);
            else
                snprintf(next, sizeof(next), "%s://%s/%s", scheme, host, loc);
        }
        return http_once_t(next, out, out_max, out_len, err, err_max, tmo_ms);
    }

    int blen = total - body_off;
    if (blen < 0) blen = 0;

    if (header_has(g_raw, hlen, "Transfer-Encoding", "chunked")) {
        blen = chunked_decode(g_raw + body_off, blen);
    } else {
        int cl = header_value_int(g_raw, hlen, "Content-Length");
        if (cl >= 0 && cl < blen) blen = cl;
    }

    if (blen >= out_max) blen = out_max - 1;
    if (blen > 0) memcpy(out, g_raw + body_off, (size_t)blen);
    out[blen] = 0;
    *out_len = blen;
    return 0;
}

int WJZKernel_http_get(const char *url, char *out, int out_max, int *out_len,
                       char *err, int err_max) {
    if (!out || out_max <= 1) return -1;
    out[0] = 0;
    if (out_len) *out_len = 0;
    g_last_status = 0; g_last_redirect = 0; g_last_err[0] = 0; g_last_h2 = 0;
    if (!WJZKernel_net_ready()) {
        set_err(err, err_max, "网卡没有就绪");
        return -1;
    }
    int rc = http_once_t(url, out, out_max, out_len, err, err_max, 5000);
    if (rc != 0 && err && (strstr(err, "超时") || strstr(err, "服务器没有返回内容") || strstr(err, "连接服务器失败"))) {
        out[0] = 0; if (out_len) *out_len = 0; err[0] = 0;
        g_last_h2 = 0;
        rc = http_once_t(url, out, out_max, out_len, err, err_max, 5000);
    }
    {
        char lb[120];
        snprintf(lb, sizeof(lb), "[http] done rc=%d status=%d bytes=%d h2=%d\n",
                 rc, g_last_status, out_len ? *out_len : 0, g_last_h2);
        http_dbgstr(lb);
    }
    return rc;
}

/* 短超时版本: 应用商店拉清单等"连不上就快速回退"的场景用。 */
int WJZKernel_http_get_timeout(const char *url, char *out, int out_max, int *out_len,
                               char *err, int err_max, int tmo_ms) {
    if (!out || out_max <= 1) return -1;
    out[0] = 0;
    if (out_len) *out_len = 0;
    g_last_status = 0; g_last_redirect = 0; g_last_err[0] = 0; g_last_h2 = 0;
    if (!WJZKernel_net_ready()) {
        set_err(err, err_max, "网卡没有就绪");
        return -1;
    }
    int rc = http_once_t(url, out, out_max, out_len, err, err_max, tmo_ms);
    if (rc != 0 && err && (strstr(err, "超时") || strstr(err, "服务器没有返回内容") || strstr(err, "连接服务器失败"))) {
        out[0] = 0; if (out_len) *out_len = 0; err[0] = 0;
        g_last_h2 = 0;
        rc = http_once_t(url, out, out_max, out_len, err, err_max, tmo_ms);
    }
    {
        char lb[120];
        snprintf(lb, sizeof(lb), "[http] done rc=%d status=%d bytes=%d h2=%d\n",
                 rc, g_last_status, out_len ? *out_len : 0, g_last_h2);
        http_dbgstr(lb);
    }
    return rc;
}

/* ── 流式下载 ───────────────────────────────────────────────────
 * 大文件不进 g_raw: 头部读进 4KB, 正文按 4KB 交给 sink 落盘。
 * 只做 http:// + Content-Length, 够自家更新服务器用。 */

int WJZKernel_http_download(const char *url, const WJZKernel_http_sink_t *sink,
                            int *out_len, char *err, int err_max) {
    if (out_len) *out_len = 0;
    if (!sink || !sink->on_data) {
        set_err(err, err_max, "下载接口没准备好");
        return -1;
    }
    if (!WJZKernel_net_ready()) {
        set_err(err, err_max, "网卡没有就绪");
        return -1;
    }

    char host[128];
    char path[512];
    uint16_t port;
    int use_tls = 0;
    if (parse_url(url, host, sizeof(host), &port, path, sizeof(path), &use_tls) != 0) {
        set_err(err, err_max, "网址格式不对");
        return -1;
    }
    if (use_tls) {
        set_err(err, err_max, "下载暂不支持 https");
        return -1;
    }

    uint32_t ip;
    if (WJZKernel_net_resolve(host, &ip, 4000) != 0) {
        set_err(err, err_max, "域名解析失败");
        return -1;
    }
    if (WJZKernel_net_tcp_connect(ip, port, 5000) != 0) {
        set_err(err, err_max, "连接服务器失败");
        return -1;
    }

    char hosthdr[160];
    if ((!use_tls && port == 80) || (use_tls && port == 443))
        snprintf(hosthdr, sizeof(hosthdr), "%s", host);
    else
        snprintf(hosthdr, sizeof(hosthdr), "%s:%u", host, (unsigned)port);

    char req[768];
    int rn = snprintf(req, sizeof(req),
        "GET %s HTTP/1.0\r\n"
        "Host: %s\r\n"
        "User-Agent: WJZOS/0.1\r\n"
        "Accept: application/octet-stream,*/*\r\n"
        "Accept-Encoding: identity\r\n"
        "Connection: close\r\n\r\n",
        path, hosthdr);
    if (rn <= 0 || rn >= (int)sizeof(req)) {
        WJZKernel_net_tcp_close();
        set_err(err, err_max, "请求太长");
        return -1;
    }
    if (WJZKernel_net_tcp_send(req, rn, 5000) != 0) {
        WJZKernel_net_tcp_close();
        set_err(err, err_max, "发送请求失败");
        return -1;
    }

    static char hdr[4096];
    int hl = 0;
    int idle = 0;
    hdr[0] = 0;
    for (;;) {
        if (strstr(hdr, "\r\n\r\n")) break;
        int space = (int)sizeof(hdr) - 1 - hl;
        if (space <= 0) {
            WJZKernel_net_tcp_close();
            set_err(err, err_max, "响应头太长");
            return -1;
        }
        int n = WJZKernel_net_tcp_recv(hdr + hl, space, 5000);
        if (n > 0) {
            hl += n;
            hdr[hl] = 0;
            idle = 0;
            continue;
        }
        if (n == 0) {
            idle += 5000;
            if (idle >= 20000) {
                WJZKernel_net_tcp_close();
                set_err(err, err_max, "等响应头超时");
                return -1;
            }
            continue;
        }
        WJZKernel_net_tcp_close();
        set_err(err, err_max, "连接在响应头前断开");
        return -1;
    }

    char *hdr_end = strstr(hdr, "\r\n\r\n");
    int hlen = (int)(hdr_end - hdr) + 4;
    int body_off = hlen;

    int status = 0;
    {
        const char *sp = strchr(hdr, ' ');
        if (sp) status = atoi(sp + 1);
    }
    g_last_status = status;
    if (status != 200) {
        char msg[64];
        snprintf(msg, sizeof(msg), "服务器返回 HTTP %d", status);
        WJZKernel_net_tcp_close();
        set_err(err, err_max, msg);
        return -1;
    }
    if (header_has(hdr, hlen, "Transfer-Encoding", "chunked")) {
        WJZKernel_net_tcp_close();
        set_err(err, err_max, "服务器用了 chunked, 下载暂不支持");
        return -1;
    }

    int cl = header_value_int(hdr, hlen, "Content-Length");
    if (cl <= 0) {
        WJZKernel_net_tcp_close();
        set_err(err, err_max, "服务器没给 Content-Length");
        return -1;
    }
    if (cl > 512 * 1024 * 1024) {
        WJZKernel_net_tcp_close();
        set_err(err, err_max, "文件太大 (超过 512MB)");
        return -1;
    }

    if (sink->on_start && sink->on_start(cl, sink->ud) != 0) {
        WJZKernel_net_tcp_close();
        set_err(err, err_max, "无法创建目标文件");
        return -1;
    }

    int received = 0;
    int left = hl - body_off;
    if (left > 0) {
        if (sink->on_data(hdr + body_off, left, sink->ud) != 0) {
            WJZKernel_net_tcp_close();
            set_err(err, err_max, "写入失败");
            return -1;
        }
        received += left;
    }

    static char body[16384];
    idle = 0;
    while (received < cl) {
        int want = cl - received;
        if (want > (int)sizeof(body)) want = (int)sizeof(body);
        int n = WJZKernel_net_tcp_recv(body, want, 5000);
        if (n > 0) {
            if (sink->on_data(body, n, sink->ud) != 0) {
                WJZKernel_net_tcp_close();
                set_err(err, err_max, "写入失败");
                return -1;
            }
            received += n;
            idle = 0;
            continue;
        }
        if (n == 0) {
            idle += 5000;
            if (idle >= 30000) {
                WJZKernel_net_tcp_close();
                set_err(err, err_max, "下载超时");
                return -1;
            }
            continue;
        }
        WJZKernel_net_tcp_close();
        set_err(err, err_max, "连接中断, 文件不完整");
        return -1;
    }

    WJZKernel_net_tcp_close();
    if (out_len) *out_len = received;
    return 0;
}
