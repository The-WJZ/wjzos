/*
 * font.c - 内嵌 CJK 点阵字体查询
 *
 * font_cjk.bin 格式 (小端):
 *   'W','J','Z','F' | u16 version | u16 ascii_count | u32 cjk_count
 *   95 * 16 字节 ASCII (0x20..0x7E)
 *   cjk_count * { u32 codepoint; u8 bitmap[32] }
 *
 * CJK 表按 codepoint 升序排列，查询使用二分查找。
 */

#include "font.h"
#include <stddef.h>

extern const uint8_t font_cjk_blob[];
extern const uint8_t font_cjk_blob_end[];

#define FONT_MAGIC0           'W'
#define FONT_MAGIC1           'J'
#define FONT_MAGIC2           'Z'
#define FONT_MAGIC3           'F'
#define FONT_VERSION          1

#define FONT_ASCII_COUNT      95
#define FONT_ASCII_BASE       0x20
#define FONT_ASCII_LAST       0x7E
#define FONT_ASCII_GLYPH_SIZE 16

#define FONT_HEADER_SIZE      12
#define FONT_CJK_ENTRY_SIZE   36
#define FONT_CJK_BITMAP_SIZE  32

static const uint8_t *g_ascii;
static const uint8_t *g_cjk;
static uint32_t       g_cjk_count;
static int            g_state;      /* 0 = 未初始化, 1 = 可用, -1 = 数据损坏 */

static uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

int WJZKernel_font_init(void) {
    const uint8_t *blob;
    uintptr_t begin;
    uintptr_t end;
    size_t    size;
    size_t    need;
    uint32_t  count;
    uint32_t  i;
    uint32_t  prev = 0;

    if (g_state == 1)  return 0;
    if (g_state == -1) return -1;

    begin = (uintptr_t)font_cjk_blob;
    end   = (uintptr_t)font_cjk_blob_end;
    if (end <= begin) {
        g_state = -1;
        return -1;
    }

    blob = (const uint8_t *)begin;
    size = (size_t)(end - begin);

    if (size < FONT_HEADER_SIZE) {
        g_state = -1;
        return -1;
    }
    if (blob[0] != FONT_MAGIC0 || blob[1] != FONT_MAGIC1 ||
        blob[2] != FONT_MAGIC2 || blob[3] != FONT_MAGIC3) {
        g_state = -1;
        return -1;
    }
    if (rd_u16(blob + 4) != FONT_VERSION ||
        rd_u16(blob + 6) != FONT_ASCII_COUNT) {
        g_state = -1;
        return -1;
    }

    count = rd_u32(blob + 8);
    need  = (size_t)FONT_HEADER_SIZE
          + (size_t)FONT_ASCII_COUNT * FONT_ASCII_GLYPH_SIZE
          + (size_t)count * FONT_CJK_ENTRY_SIZE;
    if (need != size) {
        g_state = -1;
        return -1;
    }

    g_ascii     = blob + FONT_HEADER_SIZE;
    g_cjk       = g_ascii + (size_t)FONT_ASCII_COUNT * FONT_ASCII_GLYPH_SIZE;
    g_cjk_count = count;

    /* 二分查找要求严格升序，顺便校验表内容。 */
    for (i = 0; i < count; i++) {
        uint32_t cp = rd_u32(g_cjk + (size_t)i * FONT_CJK_ENTRY_SIZE);
        if (i > 0 && cp <= prev) {
            g_ascii     = NULL;
            g_cjk       = NULL;
            g_cjk_count = 0;
            g_state     = -1;
            return -1;
        }
        prev = cp;
    }

    g_state = 1;
    return 0;
}

const uint8_t *WJZKernel_font_ascii(uint8_t ch) {
    if (g_state != 1) return NULL;
    if (ch < FONT_ASCII_BASE || ch > FONT_ASCII_LAST) return NULL;

    return g_ascii + (size_t)(ch - FONT_ASCII_BASE) * FONT_ASCII_GLYPH_SIZE;
}

const uint8_t *WJZKernel_font_cjk(uint32_t codepoint) {
    uint32_t lo;
    uint32_t hi;

    if (g_state != 1) return NULL;

    lo = 0;
    hi = g_cjk_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        const uint8_t *entry = g_cjk + (size_t)mid * FONT_CJK_ENTRY_SIZE;
        uint32_t cp = rd_u32(entry);

        if (cp == codepoint) {
            return entry + 4;
        }
        if (cp < codepoint) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    return NULL;
}
