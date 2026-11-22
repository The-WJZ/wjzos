/*
 * html.h — 极简 HTML 解析: 网页 → 若干带样式的文本块
 */

#ifndef WJZKERNEL_HTML_H
#define WJZKERNEL_HTML_H

#include <stdint.h>

#define WJZKERNEL_HTML_STYLE_BODY  0
#define WJZKERNEL_HTML_STYLE_H1    1
#define WJZKERNEL_HTML_STYLE_H2    2
#define WJZKERNEL_HTML_STYLE_H3    3
#define WJZKERNEL_HTML_STYLE_ITEM  4   /* 列表项, 前面带圆点 */
#define WJZKERNEL_HTML_STYLE_LINK  5
#define WJZKERNEL_HTML_STYLE_CODE  6

typedef struct {
    uint8_t     style;
    uint16_t    len;
    const char *text;
} WJZKernel_html_block_t;

/* 一个链接: 落在某个块的 [start, end) 字节区间, href 存在 href_buf 里 */
#define WJZKERNEL_HTML_MAX_LINKS 96

typedef struct {
    uint16_t block;
    uint16_t start;
    uint16_t end;
    uint16_t href;      /* href_buf 内的偏移 */
} WJZKernel_html_link_t;

/* 返回块数 (>0) 或 -1。title 取 <title> 的内容。
 * links/nlinks 可为 NULL; href_buf 收链接地址, 空串表示不可点 (如 javascript:) */
int WJZKernel_html_parse(const char *html, int len,
                         char *title, int title_max,
                         WJZKernel_html_block_t *blocks, int max_blocks,
                         char *arena, int arena_max,
                         WJZKernel_html_link_t *links, int max_links, int *nlinks,
                         char *href_buf, int href_max);

#endif
