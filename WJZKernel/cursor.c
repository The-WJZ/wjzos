/*
 * cursor.c — 软件鼠标指针 (白色圆形)
 *
 * 一个白色实心圆 + 1 像素黑色描边: 在深色终端背景上很醒目, 压到浅色文字
 * 上也因为黑边而不会糊成一片。
 *
 * 背景用"保存/恢复"的方式处理: 移动前把指针矩形下的像素存进 s_under,
 * 移动时先写回旧位置, 再在新位置保存并画圆。这样不需要合成器, 也不会
 * 擦掉屏幕上的文字。
 *
 * 圆形是逐像素算出来的, 不做抗锯齿 (整数平方比较), 始终保持纯色 1bpp
 * 风格, 和字模观感一致。
 */

#include "WJZKernel.h"
#include "fb.h"
#include "cursor.h"

#define CUR_D       14                  /* 直径 (像素) */
#define CUR_W       CUR_D
#define CUR_H       CUR_D
#define CUR_R       7                   /* 外半径 (含描边) */
#define CUR_INNER   6                   /* 白色实心部分半径 */
#define CUR_SPEED   2

#define CUR_OUTLINE 0x000000u
#define CUR_FILL    0xFFFFFFu

static int32_t  s_x, s_y;
static int      s_ready;
static int      s_visible;
static uint32_t s_under[CUR_W * CUR_H];

/* 像素相对圆心的整数偏移: 中心在 (r, r), 见 cursor_draw */
#define CUR_CX (CUR_D / 2)
#define CUR_CY (CUR_D / 2)

static void cursor_save(void) {
    for (int y = 0; y < CUR_H; y++)
        for (int x = 0; x < CUR_W; x++)
            s_under[y * CUR_W + x] =
                WJZKernel_fb_getpixel((uint32_t)(s_x + x), (uint32_t)(s_y + y));
}

static void cursor_restore(void) {
    for (int y = 0; y < CUR_H; y++)
        for (int x = 0; x < CUR_W; x++)
            WJZKernel_fb_putpixel((uint32_t)(s_x + x), (uint32_t)(s_y + y),
                                  s_under[y * CUR_W + x]);
}

static void cursor_draw(void) {
    for (int y = 0; y < CUR_H; y++) {
        for (int x = 0; x < CUR_W; x++) {
            /* 用 2 倍坐标避免 0.5 像素中心的浮点运算:
             * 比较 (2x+1-2cx)^2 + (2y+1-2cy)^2 与 (2r)^2 */
            int ddx = 2 * x + 1 - 2 * CUR_CX;
            int ddy = 2 * y + 1 - 2 * CUR_CY;
            int d2  = ddx * ddx + ddy * ddy;

            if (d2 <= (2 * CUR_INNER) * (2 * CUR_INNER)) {
                WJZKernel_fb_putpixel((uint32_t)(s_x + x),
                                      (uint32_t)(s_y + y), CUR_FILL);
            } else if (d2 <= (2 * CUR_R) * (2 * CUR_R)) {
                WJZKernel_fb_putpixel((uint32_t)(s_x + x),
                                      (uint32_t)(s_y + y), CUR_OUTLINE);
            }
        }
    }
}

static void cursor_clamp(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();
    int32_t max_x, max_y;

    if (!fb || !fb->valid) return;

    max_x = (int32_t)fb->width  - CUR_W;
    max_y = (int32_t)fb->height - CUR_H;
    if (max_x < 0) max_x = 0;
    if (max_y < 0) max_y = 0;

    if (s_x < 0) s_x = 0;
    if (s_y < 0) s_y = 0;
    if (s_x > max_x) s_x = max_x;
    if (s_y > max_y) s_y = max_y;
}

void WJZKernel_cursor_init(void) {
    WJZKernel_FB *fb = WJZKernel_fb_get();

    s_ready = 0;
    s_visible = 0;
    if (!fb || !fb->valid) return;
    if (fb->bpp != 32 && fb->bpp != 24) return;

    s_x = (int32_t)fb->width / 2  - CUR_CX;
    s_y = (int32_t)fb->height / 2 - CUR_CY;
    cursor_clamp();

    s_ready = 1;
    WJZKernel_cursor_show();
}

void WJZKernel_cursor_hide(void) {
    if (!s_ready || !s_visible) return;
    cursor_restore();
    s_visible = 0;
}

void WJZKernel_cursor_show(void) {
    if (!s_ready) return;
    if (s_visible) cursor_restore();
    cursor_clamp();
    cursor_save();
    cursor_draw();
    s_visible = 1;
}

void WJZKernel_cursor_move(int32_t dx, int32_t dy) {
    if (!s_ready) return;

    WJZKernel_cursor_hide();
    s_x += dx * CUR_SPEED;
    s_y -= dy * CUR_SPEED;          /* PS/2 的 dy 向上为正 */
    cursor_clamp();
    WJZKernel_cursor_show();
}

/* 绝对定位: 数位板/触控送来的是屏幕坐标 (圆心), 直接搬过去。
 * 相对设备走不到这里 —— 它的 dy 语义是"向上为正", 只有增量才有意义。 */
void WJZKernel_cursor_set(int32_t cx, int32_t cy) {
    if (!s_ready) return;

    WJZKernel_cursor_hide();
    s_x = cx - CUR_CX;
    s_y = cy - CUR_CY;
    cursor_clamp();
    WJZKernel_cursor_show();
}

/* 位置不变, 重新采一次背景。整块重绘之后调用, 不会把旧像素贴回去。 */
void WJZKernel_cursor_refresh(void) {
    if (!s_ready) return;
    s_visible = 0;          /* 旧位置那点已经不重要了, 不要 restore */
    cursor_clamp();
    cursor_save();
    cursor_draw();
    s_visible = 1;
}

/* 返回圆心坐标 (方便以后做点击命中判定) */
int WJZKernel_cursor_position(int32_t *x, int32_t *y) {
    if (!s_ready) return 0;
    if (x) *x = s_x + CUR_CX;
    if (y) *y = s_y + CUR_CY;
    return 1;
}

/* 矩形与指针矩形是否相交 (左闭右开) */
int WJZKernel_cursor_overlaps_rect(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!s_ready || !s_visible) return 0;

    if (x + w <= s_x || s_x + CUR_W <= x) return 0;
    if (y + h <= s_y || s_y + CUR_H <= y) return 0;
    return 1;
}

int WJZKernel_cursor_is_visible(void) {
    return (s_ready && s_visible) ? 1 : 0;
}
