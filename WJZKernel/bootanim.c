/*
 * bootanim.c — 开机动画
 *
 * 帧缓冲一就位、定时器起来之后立刻播, 整段 1.2 秒:
 *   WJZOS 五个大字逐字升起, 下面一条进度条从左长到右,
 *   最后补一行版本号, 然后交回控制台。
 *
 * 没有花哨的淡入淡出: 线性帧缓冲上做 alpha 要逐像素读改写, 不值得。
 * 逐行显影 + 进度条已经够像"在启动"了, 也不会拖慢 UEFI 那 49 秒。
 */

#include "WJZKernel.h"
#include "fb.h"
#include "font.h"
#include "cursor.h"
#include <stdint.h>

#define ANIM_BG     0x0B0D12
#define ANIM_FG     0xF2F4F8
#define ANIM_ACCENT 0x4CC2FF
#define ANIM_SUB    0x8A8F99
#define ANIM_TRACK  0x1B1E26

/* 只画字模的第 r0..r1 行 (用来做"从下往上长出来"的效果) */
static void glyph_rows(int x, int y, unsigned char ch, int scale, int r0, int r1,
                       uint32_t fg) {
    const uint8_t *g = WJZKernel_font_ascii(ch);
    if (!g) return;
    if (r0 < 0) r0 = 0;
    if (r1 > 16) r1 = 16;
    for (int gy = r0; gy < r1; gy++) {
        for (int gx = 0; gx < 8; gx++) {
            int on = (g[gy] >> (7 - gx)) & 1;
            if (!on) continue;
            for (int sy = 0; sy < scale; sy++)
                for (int sx = 0; sx < scale; sx++)
                    WJZKernel_fb_putpixel((uint32_t)(x + gx * scale + sx),
                                          (uint32_t)(y + gy * scale + sy), fg);
        }
    }
}

void WJZKernel_boot_animation(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    if (!fb || !fb->valid) return;

    const int W = (int)fb->width;
    const int H = (int)fb->height;
    const char *word = "WJZOS";

    int scale = W / 90;
    if (H / 56 < scale) scale = H / 56;
    if (scale < 5) scale = 5;
    if (scale > 16) scale = 16;

    const int cw = 8 * scale;
    const int gap = 2 * scale;
    const int total = 5 * cw + 4 * gap;
    const int x0 = (W - total) / 2;
    const int y0 = H / 2 - (16 * scale) / 2 - 14;

    WJZKernel_console_caret(0);      /* 开机动画占满屏幕 */
    WJZKernel_cursor_hide();
    WJZKernel_fb_fill(0, 0, (uint32_t)W, (uint32_t)H, ANIM_BG);

    const int bar_w = total < 320 ? total : 320;
    const int bar_x = (W - bar_w) / 2;
    const int bar_y = y0 + 16 * scale + 40;

    int drawn[5] = { 0, 0, 0, 0, 0 };
    int bar_drawn = 0;
    int sub_drawn = 0;

    WJZKernel_fb_fill((uint32_t)bar_x, (uint32_t)bar_y, (uint32_t)bar_w, 3, ANIM_TRACK);

    uint64_t t0 = WJZKernel_timer_monotonic_ns();

    for (;;) {
        uint64_t ms = (WJZKernel_timer_monotonic_ns() - t0) / 1000000ULL;

        for (int i = 0; i < 5; i++) {
            int start = i * 110;
            int rows = 0;
            if ((int)ms > start) {
                int p = (int)ms - start;
                if (p > 240) p = 240;
                rows = (p * 16) / 240;
                if (rows > 16) rows = 16;
            }
            if (rows > drawn[i]) {
                glyph_rows(x0 + i * (cw + gap), y0, (unsigned char)word[i],
                           scale, drawn[i], rows, ANIM_FG);
                drawn[i] = rows;
            }
        }

        /* 进度条 */
        {
            int p = (int)ms * bar_w / 820;
            if (p > bar_w) p = bar_w;
            if (p > bar_drawn) {
                WJZKernel_fb_fill((uint32_t)(bar_x + bar_drawn), (uint32_t)bar_y,
                                  (uint32_t)(p - bar_drawn), 3, ANIM_ACCENT);
                bar_drawn = p;
            }
        }

        /* 进度条走完之后补版本行 */
        if (ms > 900 && !sub_drawn) {
            const char *sub = WJZ_VERSION "   x86_64  microkernel";
            int sw = 0;
            for (const char *q = sub; *q; q++) sw += 8;
            int sx = (W - sw) / 2;
            for (const char *q = sub; *q; q++, sx += 8)
                glyph_rows(sx, bar_y + 22, (unsigned char)*q, 1, 0, 16, ANIM_SUB);
            sub_drawn = 1;
        }

        if (ms >= 1250) break;

        /* 最后 200ms 慢一点收尾, 前面 10ms 一帧 */
        WJZKernel_timer_sleep_ms(ms < 1060 ? 10 : 20);
    }

    WJZKernel_cursor_show();
    WJZKernel_console_caret(1);
}
