/*
 * snap.c — 屏幕快照的压缩存法
 *
 * 以前 settings / browser / 终端标签 都是直接开一块 1024*768*4 = 3MB 的静态
 * 数组存整个画面。三处加起来 18MB 静态内存, 在 16MB 的机器上直接不可能。
 *
 * 这里改成"行程编码 (RLE)": 画面里大量是同一颜色的背景, 一整行往往只有
 * 几条游程, 实测一屏 1024x768 压完几十 KB, 最坏 (每像素都不同) 会超上限,
 * 这时函数返回 -1, 调用方走"不恢复、清屏"的退路, 不会写坏内存。
 *
 * 格式:
 *   u32 magic
 *   u32 每行像素数 (pitch / 4)
 *   u32 行数
 *   u32 游程数
 *   然后每个游程: u32 颜色 (0xAARRGGBB 原样), u32 重复次数
 */

#include "WJZKernel.h"
#include "fb.h"
#include <stdint.h>
#include <string.h>

#define SNAP_MAGIC 0x534E4150u          /* "SNAP" */

/* 一块快照缓冲的建议大小: 够绝大多数画面, 又小于页分配器的单块上限 */
#define SNAP_CAP   (352u * 1024u)

uint32_t WJZKernel_snap_cap(void) { return SNAP_CAP; }

static uint32_t *fb_row(int y) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) return NULL;
    return (uint32_t *)(uintptr_t)(fb->addr + (uint64_t)y * fb->pitch);
}

int WJZKernel_snap_encode(uint8_t *out, uint32_t cap, int y0) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid || !out || cap < 24) return -1;
    if (y0 < 0) y0 = 0;
    if ((uint32_t)y0 >= fb->height) return -1;

    uint32_t w     = fb->pitch / 4u;
    uint32_t rows  = fb->height - (uint32_t)y0;
    uint32_t *hdr  = (uint32_t *)(void *)out;
    uint32_t pos   = 16;                 /* 4 个 u32 头 */
    uint32_t runs  = 0;

    uint32_t cur = 0, cnt = 0;
    int has = 0;

    for (uint32_t y = 0; y < rows; y++) {
        uint32_t *px = fb_row((int)(y0 + (int)y));
        if (!px) return -1;
        for (uint32_t x = 0; x < w; x++) {
            uint32_t v = px[x];
            if (has && v == cur && cnt < 0xFFFFFFFFu) { cnt++; continue; }
            if (has) {
                if (pos + 8 > cap) return -1;
                *(uint32_t *)(void *)(out + pos) = cur; pos += 4;
                *(uint32_t *)(void *)(out + pos) = cnt; pos += 4;
                runs++;
            }
            cur = v; cnt = 1; has = 1;
        }
    }
    if (has) {
        if (pos + 8 > cap) return -1;
        *(uint32_t *)(void *)(out + pos) = cur; pos += 4;
        *(uint32_t *)(void *)(out + pos) = cnt; pos += 4;
        runs++;
    }

    hdr[0] = SNAP_MAGIC;
    hdr[1] = w;
    hdr[2] = rows;
    hdr[3] = runs;
    return (int)pos;
}

int WJZKernel_snap_decode(const uint8_t *in, uint32_t len, int y0) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid || !in || len < 16) return -1;

    const uint32_t *hdr = (const uint32_t *)(const void *)in;
    if (hdr[0] != SNAP_MAGIC) return -1;

    uint32_t w    = hdr[1];
    uint32_t rows = hdr[2];
    uint32_t runs = hdr[3];
    if (y0 < 0) y0 = 0;
    if ((uint32_t)y0 + rows > fb->height) return -1;
    if (w > fb->pitch / 4u) w = fb->pitch / 4u;
    if (!w || !rows) return -1;

    uint64_t total = (uint64_t)w * rows;
    uint64_t idx   = 0;
    uint32_t pos   = 16;

    for (uint32_t r = 0; r < runs && idx < total; r++) {
        if (pos + 8 > len) return -1;
        uint32_t color = *(const uint32_t *)(const void *)(in + pos); pos += 4;
        uint32_t count = *(const uint32_t *)(const void *)(in + pos); pos += 4;

        while (count && idx < total) {
            uint32_t y = (uint32_t)(idx / w);
            uint32_t x = (uint32_t)(idx % w);
            uint32_t n = w - x;                    /* 这一行还能写多少 */
            if ((uint64_t)n > count) n = count;

            uint32_t *px = fb_row((int)(y0 + (int)y));
            if (!px) return -1;
            for (uint32_t k = 0; k < n; k++) px[x + k] = color;

            idx   += n;
            count -= n;
        }
    }
    return 0;
}
