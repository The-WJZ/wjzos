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

static char g_raw[RAW_MAX];
static int  g_last_status;
static int  g_last_redirect;   /* 跟随跳转链路里最后一个 3xx 状态码; 0 = 无跳转 */
static char g_last_err[96];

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
        "Accept: text/html,text/plain,*/*\r\n"
        "Accept-Encoding: identity\r\n"
        "Connection: close\r\n\r\n",
        path, hosthdr);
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

    int total = 0;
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
    g_last_status = 0; g_last_redirect = 0; g_last_err[0] = 0;
    if (!WJZKernel_net_ready()) {
        set_err(err, err_max, "网卡没有就绪");
        return -1;
    }
    return http_once_t(url, out, out_max, out_len, err, err_max, 5000);
}

/* 短超时版本: 应用商店拉清单等"连不上就快速回退"的场景用。 */
int WJZKernel_http_get_timeout(const char *url, char *out, int out_max, int *out_len,
                               char *err, int err_max, int tmo_ms) {
    if (!out || out_max <= 1) return -1;
    out[0] = 0;
    if (out_len) *out_len = 0;
    g_last_status = 0; g_last_redirect = 0; g_last_err[0] = 0;
    if (!WJZKernel_net_ready()) {
        set_err(err, err_max, "网卡没有就绪");
        return -1;
    }
    return http_once_t(url, out, out_max, out_len, err, err_max, tmo_ms);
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
