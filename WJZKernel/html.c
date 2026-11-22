/*
 * html.c — 极简 HTML 解析器
 *
 * 不做完整 DOM: 只把正文抽出来, 按 <h1>..<h3> / <p> / <li> / <br> 切块,
 * 顺便解一下常见实体 (&amp; &#20013; ...), 丢掉 <script>/<style>/注释。
 * 浏览器再按块排版。
 */

#include "html.h"
#include <stdint.h>
#include <string.h>

typedef struct {
    const char *s;
    int n;
} span_t;

static int is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

static char lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int name_is(const char *p, int n, const char *want) {
    int m = (int)strlen(want);
    if (n != m) return 0;
    for (int i = 0; i < n; i++)
        if (lower(p[i]) != want[i]) return 0;
    return 1;
}

/* 解码一个实体, 返回消耗的字节数, 写出 UTF-8; 0 = 不是实体 */
static int decode_entity(const char *p, int len, char *out, int out_max) {
    if (len < 3 || p[0] != '&') return 0;
    int semi = -1;
    for (int i = 1; i < len && i < 12; i++) {
        if (p[i] == ';') { semi = i; break; }
        if (p[i] == ' ' || p[i] == '<') break;
    }
    if (semi < 0) return 0;

    const char *e = p + 1;
    int n = semi - 1;
    uint32_t cp = 0;
    int consumed = semi + 1;

    if (n > 1 && e[0] == '#') {
        int hex = (e[1] == 'x' || e[1] == 'X');
        int i = hex ? 2 : 1;
        if (i >= n) return 0;
        cp = 0;
        for (; i < n; i++) {
            char c = e[i];
            int v;
            if (c >= '0' && c <= '9') v = c - '0';
            else if (hex && c >= 'a' && c <= 'f') v = c - 'a' + 10;
            else if (hex && c >= 'A' && c <= 'F') v = c - 'A' + 10;
            else return 0;
            cp = cp * (hex ? 16 : 10) + (uint32_t)v;
            if (cp > 0x10FFFF) return 0;
        }
        if (cp == 0) return 0;
    } else if (name_is(e, n, "amp"))  cp = '&';
    else if (name_is(e, n, "lt"))     cp = '<';
    else if (name_is(e, n, "gt"))     cp = '>';
    else if (name_is(e, n, "quot"))   cp = '"';
    else if (name_is(e, n, "apos"))   cp = '\'';
    else if (name_is(e, n, "nbsp"))   cp = ' ';
    else if (name_is(e, n, "middot")) cp = 0xB7;
    else if (name_is(e, n, "mdash"))  cp = 0x2014;
    else if (name_is(e, n, "ndash"))  cp = 0x2013;
    else if (name_is(e, n, "hellip")) cp = 0x2026;
    else if (name_is(e, n, "copy"))   cp = 0xA9;
    else return 0;

    /* 编码 UTF-8 */
    int k = 0;
    if (cp < 0x80) {
        if (out_max < 1) return consumed;
        out[k++] = (char)cp;
    } else if (cp < 0x800) {
        if (out_max < 2) return consumed;
        out[k++] = (char)(0xC0 | (cp >> 6));
        out[k++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        if (out_max < 3) return consumed;
        out[k++] = (char)(0xE0 | (cp >> 12));
        out[k++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[k++] = (char)(0x80 | (cp & 0x3F));
    } else {
        if (out_max < 4) return consumed;
        out[k++] = (char)(0xF0 | (cp >> 18));
        out[k++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[k++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[k++] = (char)(0x80 | (cp & 0x3F));
    }
    out[k] = 0;
    return consumed;
}

static span_t find_close(const char *html, int len, int from, const char *tag) {
    span_t r = { NULL, 0 };
    for (int i = from; i + 1 < len; i++) {
        if (html[i] != '<' || html[i + 1] != '/') continue;
        int j = i + 2;
        int k = 0;
        while (j + k < len && is_ws(html[j + k])) k++;
        int n = 0;
        while (j + k + n < len && lower(html[j + k + n]) == tag[n] && tag[n]) n++;
        if (n > 0 && tag[n] == 0) {
            int m = j + k + n;
            while (m < len && html[m] != '>') m++;
            if (m < len) m++;
            r.s = html + m;
            r.n = len - m;
            return r;
        }
    }
    return r;
}

/* 解析标签里 href 的值, 写进 out (解 &amp;), 返回长度; -1 = 没有 */
static int parse_href(const char *html, int j, int gt, char *out, int max) {
    int i = j;
    while (i + 4 <= gt) {
        if (lower(html[i]) == 'h' && lower(html[i + 1]) == 'r' &&
            lower(html[i + 2]) == 'e' && lower(html[i + 3]) == 'f' &&
            (i == j || !((lower(html[i - 1]) >= 'a' && lower(html[i - 1]) <= 'z') ||
                         lower(html[i - 1]) == '-' || lower(html[i - 1]) == '_'))) {
            int k = i + 4;
            while (k < gt && is_ws(html[k])) k++;
            if (k >= gt || html[k] != '=') { i++; continue; }
            k++;
            while (k < gt && is_ws(html[k])) k++;
            if (k >= gt) return -1;
            char q = html[k];
            int quoted = (q == '"' || q == '\'');
            if (quoted) k++;
            int n = 0;
            while (k < gt && (quoted ? html[k] != q : !is_ws(html[k]) && html[k] != '>')) {
                if (html[k] == '&' && k + 4 < gt &&
                    lower(html[k + 1]) == 'a' && lower(html[k + 2]) == 'm' &&
                    lower(html[k + 3]) == 'p' && html[k + 4] == ';') {
                    if (n < max - 1) out[n++] = '&';
                    k += 5;
                    continue;
                }
                if (n < max - 1) out[n++] = html[k];
                k++;
            }
            out[n] = 0;
            return n;
        }
        i++;
    }
    return -1;
}

static void add_link(WJZKernel_html_link_t *links, int max_links, int *nlinks,
                     int block, int start, int end, int href) {
    if (!links || !nlinks || href < 0) return;
    if (end <= start || *nlinks >= max_links) return;
    links[*nlinks].block = (uint16_t)block;
    links[*nlinks].start = (uint16_t)start;
    links[*nlinks].end   = (uint16_t)end;
    links[*nlinks].href  = (uint16_t)href;
    (*nlinks)++;
}

int WJZKernel_html_parse(const char *html, int len,
                         char *title, int title_max,
                         WJZKernel_html_block_t *blocks, int max_blocks,
                         char *arena, int arena_max,
                         WJZKernel_html_link_t *links, int max_links, int *nlinks,
                         char *href_buf, int href_max) {
    int nblocks = 0;
    int used = 0;
    int cur_start = 0;
    int cur_len = 0;
    int style = WJZKERNEL_HTML_STYLE_BODY;
    int in_pre = 0;
    int title_len = 0;
    int in_link = 0, link_block = 0, link_start = 0, link_href = -1;
    int href_used = 0;

    if (title && title_max > 0) title[0] = 0;
    if (nlinks) *nlinks = 0;
    if (href_buf && href_max > 0) href_buf[0] = 0;

    #define FLUSH() do {                                                  \
        while (cur_len > 0 && arena[cur_start + cur_len - 1] == ' ') cur_len--; \
        if (in_link) {                                                    \
            add_link(links, max_links, nlinks, nblocks, link_start, cur_len, link_href); \
            in_link = 0;                                                  \
        }                                                                 \
        if (cur_len > 0 && nblocks < max_blocks) {                        \
            blocks[nblocks].style = (uint8_t)style;                       \
            blocks[nblocks].len = (uint16_t)(cur_len > 0xFFFF ? 0xFFFF : cur_len); \
            blocks[nblocks].text = arena + cur_start;                     \
            nblocks++;                                                    \
            cur_start = used;                                             \
            cur_len = 0;                                                  \
        }                                                                 \
    } while (0)

    int i = 0;
    while (i < len) {
        if (html[i] == '<') {
            if (i + 3 < len && html[i + 1] == '!' && html[i + 2] == '-' &&
                html[i + 3] == '-') {
                for (i += 4; i + 2 < len; i++)
                    if (html[i] == '-' && html[i + 1] == '-' && html[i + 2] == '>') {
                        i += 3;
                        break;
                    }
                continue;
            }
            /* 标签 */
            int j = i + 1;
            int closing = 0;
            if (j < len && html[j] == '/') { closing = 1; j++; }
            int ns = j;
            while (j < len && ((lower(html[j]) >= 'a' && lower(html[j]) <= 'z') ||
                               (html[j] >= '0' && html[j] <= '9'))) j++;
            int nn = j - ns;
            /* 找到 '>' */
            int gt = j;
            while (gt < len && html[gt] != '>') gt++;
            int after = (gt < len) ? gt + 1 : len;

            if (!closing && nn > 0 && name_is(html + ns, nn, "title")) {
                /* 找 </title 的位置当正文结尾, 再接着正常扫标签 */
                int end = len;
                for (int k = after; k + 7 < len; k++) {
                    if (html[k] != '<' || html[k + 1] != '/') continue;
                    int m = k + 2;
                    while (m < len && is_ws(html[m])) m++;
                    if (m + 5 <= len && name_is(html + m, 5, "title")) { end = k; break; }
                }
                int tlen = end - after;
                while (tlen > 0 && is_ws(html[after + tlen - 1])) tlen--;
                if (tlen > title_max - 1) tlen = title_max - 1;
                if (title && title_max > 0 && tlen > 0) {
                    memcpy(title, html + after, (size_t)tlen);
                    title[tlen] = 0;
                    title_len = tlen;
                }
                i = end;
                (void)title_len;
                continue;
            }

            if (!closing && nn > 0 && (name_is(html + ns, nn, "script") ||
                                       name_is(html + ns, nn, "style"))) {
                const char *nm = name_is(html + ns, nn, "script") ? "script" : "style";
                span_t rest = find_close(html, len, after, nm);
                i = rest.s ? (int)(rest.s - html) : len;
                continue;
            }

            if (nn > 0 && name_is(html + ns, nn, "a")) {
                if (!closing) {
                    link_href = -1;
                    if (href_buf && href_used < href_max - 1) {
                        int off = href_used;
                        int hl = parse_href(html, j, gt, href_buf + off,
                                            href_max - off);
                        if (hl > 0) {
                            link_href = off;
                            href_used = off + hl + 1;
                        }
                    }
                    in_link = 1;
                    link_block = nblocks;
                    link_start = cur_len;
                    (void)link_block;
                } else if (in_link) {
                    int e = cur_len;
                    while (e > 0 && arena[cur_start + e - 1] == ' ') e--;
                    add_link(links, max_links, nlinks, nblocks,
                             link_start, e, link_href);
                    in_link = 0;
                }
                i = after;
                continue;
            }

            int is_block =
                (nn > 0 && (name_is(html + ns, nn, "p") ||
                            name_is(html + ns, nn, "div") ||
                            name_is(html + ns, nn, "br") ||
                            name_is(html + ns, nn, "tr") ||
                            name_is(html + ns, nn, "table") ||
                            name_is(html + ns, nn, "ul") ||
                            name_is(html + ns, nn, "ol") ||
                            name_is(html + ns, nn, "section") ||
                            name_is(html + ns, nn, "article") ||
                            name_is(html + ns, nn, "header") ||
                            name_is(html + ns, nn, "footer") ||
                            name_is(html + ns, nn, "nav") ||
                            name_is(html + ns, nn, "blockquote") ||
                            name_is(html + ns, nn, "pre") ||
                            name_is(html + ns, nn, "h1") ||
                            name_is(html + ns, nn, "h2") ||
                            name_is(html + ns, nn, "h3") ||
                            name_is(html + ns, nn, "h4") ||
                            name_is(html + ns, nn, "h5") ||
                            name_is(html + ns, nn, "h6") ||
                            name_is(html + ns, nn, "li")));

            if (is_block) {
                FLUSH();
                if (name_is(html + ns, nn, "h1")) style = WJZKERNEL_HTML_STYLE_H1;
                else if (name_is(html + ns, nn, "h2")) style = WJZKERNEL_HTML_STYLE_H2;
                else if (name_is(html + ns, nn, "h3") || name_is(html + ns, nn, "h4") ||
                         name_is(html + ns, nn, "h5") || name_is(html + ns, nn, "h6"))
                    style = WJZKERNEL_HTML_STYLE_H3;
                else if (name_is(html + ns, nn, "li")) style = WJZKERNEL_HTML_STYLE_ITEM;
                else if (name_is(html + ns, nn, "pre")) { style = WJZKERNEL_HTML_STYLE_CODE; in_pre = 1; }
                if (closing) {
                    if (in_pre) in_pre = 0;
                    style = WJZKERNEL_HTML_STYLE_BODY;
                }
            } else if (!closing && nn > 0 && name_is(html + ns, nn, "img")) {
                if (cur_len + 6 < arena_max) {
                    const char *pic = "[图片]";
                    memcpy(arena + used, pic, 6);
                    used += 6; cur_len += 6;
                }
            }
            i = after;
            continue;
        }

        /* 文本 */
        char c = html[i];
        if (c == '&') {
            char tmp[8];
            int used_ent = decode_entity(html + i, len - i, tmp, (int)sizeof(tmp));
            if (used_ent > 0) {
                int tl = (int)strlen(tmp);
                if (used + tl < arena_max) {
                    memcpy(arena + used, tmp, (size_t)tl);
                    used += tl; cur_len += tl;
                }
                i += used_ent;
                continue;
            }
        }

        if (!in_pre && is_ws(c)) {
            /* 折叠空白: 块首不放空格 */
            int k = i;
            while (k < len && is_ws(html[k])) k++;
            if (cur_len > 0 && used < arena_max) {
                arena[used++] = ' ';
                cur_len++;
            }
            i = k;
            continue;
        }

        if (used < arena_max) {
            arena[used++] = c;
            cur_len++;
        }
        i++;
    }
    FLUSH();
    #undef FLUSH

    if (used < arena_max) arena[used] = 0;
    return nblocks;
}
