/*
 * fb.c — WJZOS 线性帧缓冲实现
 *
 * 只依赖 multiboot2 信息区和自身状态, 不依赖 console/VGA 文本模式。
 * 所有绘制都按 pitch (每行字节数) 寻址, 并裁剪到 width/height。
 */

#include "fb.h"
#include <string.h>     /* memcpy: 整行滚动搬运 */

extern void *WJZKernel_mm_alloc_pages(int order);

static WJZKernel_FB  g_fb;
static WJZKernel_FB *g_fb_ptr = 0;

/* 软件帧缓冲: qemu-wasm 的 -nographic/multiboot1 不提供显示设备,
 * 桌面渲染直接写到这块 BSS 内存, 再由串口图块流送到浏览器。 */
static uint32_t g_soft_fb[1024 * 768] __attribute__((aligned(4096)));

/* 浏览器串口帧流: 32x32 图块的脏标记。绘制函数顺手标脏,
 * 空闲时由主循环把脏块编码后经 COM1 发给 qemu-wasm。 */
static uint8_t g_fb_dirty[64 * 64];
static uint32_t g_fb_generation;

uint32_t WJZKernel_fb_generation(void) {
    return g_fb_generation;
}

static void fb_mark_dirty(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    WJZKernel_FB *fb = g_fb_ptr;
    if (!fb || !fb->valid || w == 0 || h == 0) return;
    g_fb_generation++;
    if (x >= fb->width || y >= fb->height) return;
    if (w > fb->width - x) w = fb->width - x;
    if (h > fb->height - y) h = fb->height - y;
    uint32_t cols = (fb->width + 31) / 32;
    uint32_t tx0 = x / 32, tx1 = (x + w - 1) / 32;
    uint32_t ty0 = y / 32, ty1 = (y + h - 1) / 32;
    for (uint32_t ty = ty0; ty <= ty1 && ty < 64; ty++) {
        for (uint32_t tx = tx0; tx <= tx1 && tx < 64; tx++) {
            uint32_t idx = ty * cols + tx;
            if (idx < 64 * 64) g_fb_dirty[idx] = 1;
        }
    }
}

void WJZKernel_fb_mark_all_dirty(void) {
    memset(g_fb_dirty, 1, sizeof(g_fb_dirty));
}

int WJZKernel_fb_take_dirty_tile(int idx) {
    if (idx < 0 || idx >= 64 * 64) return 0;
    if (!g_fb_dirty[idx]) return 0;
    g_fb_dirty[idx] = 0;
    return 1;
}

/* 把 8 位颜色通道放到 framebuffer 的字段位置 (支持 5/6/8 位掩码) */
static uint32_t pack_channel(uint32_t v, uint8_t size, uint8_t pos) {
    uint32_t mask;

    if (size == 0) return 0;
    if (size >= 32) mask = 0xFFFFFFFFu;
    else            mask = (1u << size) - 1u;

    if (size < 8)       v >>= (8 - size);
    else if (size < 32) v <<= (size - 8);

    return (v & mask) << pos;
}

static uint32_t pack_rgb(const WJZKernel_FB *fb, uint32_t rgb) {
    uint32_t r = (rgb >> 16) & 0xFF;
    uint32_t g = (rgb >> 8) & 0xFF;
    uint32_t b = rgb & 0xFF;

    return pack_channel(r, fb->red_size, fb->red_pos) |
           pack_channel(g, fb->green_size, fb->green_pos) |
           pack_channel(b, fb->blue_size, fb->blue_pos);
}

/* RGB565 小端像素解包：5/6/5 位通道扩到 8 位，返回 0x00RRGGBB */
static uint32_t fb565_unpack(uint32_t v) {
    uint32_t r = (v >> 11) & 31u;
    uint32_t g = (v >> 5)  & 63u;
    uint32_t b =  v        & 31u;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    return (r << 16) | (g << 8) | b;
}

/* 把 framebuffer 里的字段还原成 8 位通道 (pack_channel 的逆运算) */
static uint32_t unpack_channel(uint32_t v, uint8_t size, uint8_t pos) {
    uint32_t mask;

    if (size == 0) return 0;
    if (size >= 32) mask = 0xFFFFFFFFu;
    else            mask = (1u << size) - 1u;

    v = (v >> pos) & mask;

    if (size < 8)       v <<= (8 - size);
    else if (size < 32) v >>= (size - 8);

    return v & 0xFF;
}

static uint32_t unpack_rgb(const WJZKernel_FB *fb, uint32_t pixel) {
    return (unpack_channel(pixel, fb->red_size,   fb->red_pos)   << 16) |
           (unpack_channel(pixel, fb->green_size, fb->green_pos) << 8)  |
            unpack_channel(pixel, fb->blue_size,  fb->blue_pos);
}

/* 通用初始化: 两种 bootloader 信息格式最后都归到这里。
 * 掩码/位移用 multiboot 的 field_position/mask_size 表示法。 */
int WJZKernel_fb_init_raw(uint64_t addr, uint32_t pitch,
                          uint32_t width, uint32_t height, uint8_t bpp,
                          uint8_t red_pos, uint8_t red_size,
                          uint8_t green_pos, uint8_t green_size,
                          uint8_t blue_pos, uint8_t blue_size) {
    g_fb_ptr = 0;
    g_fb.valid = 0;

    if (bpp != 32 && bpp != 24) return -1;
    if (addr == 0 || pitch == 0 || width == 0 || height == 0) return -1;

    /* 页表只 identity map 了前 4GB, 超出范围的帧缓冲不可用 */
    if (addr >= 0x100000000ULL) return -1;
    if ((uint64_t)pitch * height > 0x100000000ULL - addr) return -1;

    g_fb.addr       = addr;
    g_fb.width      = width;
    g_fb.height     = height;
    g_fb.pitch      = pitch;
    g_fb.bpp        = bpp;
    g_fb.red_pos    = red_pos;
    g_fb.red_size   = red_size;
    g_fb.green_pos  = green_pos;
    g_fb.green_size = green_size;
    g_fb.blue_pos   = blue_pos;
    g_fb.blue_size  = blue_size;
    g_fb.valid      = 1;
    g_fb_ptr        = &g_fb;
    return 0;
}

int WJZKernel_fb_init_from_multiboot2(const void *mb_info) {
    const uint8_t *info;
    const uint8_t *tag;
    const uint8_t *limit;
    uint32_t total;

    g_fb_ptr = 0;
    g_fb.valid = 0;

    if (!mb_info) return -1;

    info  = (const uint8_t *)mb_info;
    total = *(const uint32_t *)info;
    if (total < 16) return -1;

    tag   = info + 8;
    limit = info + total;

    while (tag + 8 <= limit) {
        uint32_t type = *(const uint32_t *)tag;
        uint32_t size = *(const uint32_t *)(tag + 4);

        if (type == 0) break;
        if (size < 8) break;
        if (tag + size > limit) break;

        if (type == 8) {
            uint64_t addr;
            uint32_t pitch, width, height;
            uint8_t bpp, fb_type;

            /* type 8: 至少包含到 blue_mask_size, 共 38 字节 */
            if (size < 38) return -1;

            addr   = *(const uint64_t *)(tag + 8);
            pitch  = *(const uint32_t *)(tag + 16);
            width  = *(const uint32_t *)(tag + 20);
            height = *(const uint32_t *)(tag + 24);
            bpp    = tag[28];
            fb_type = tag[29];

            /* fb_type 1 = direct RGB; 2 = EGA text, 不可用 */
            if (fb_type != 1) return -1;
            if (bpp != 32 && bpp != 24) return -1;
            if (addr == 0 || pitch == 0 || width == 0 || height == 0)
                return -1;

            /* 页表只 identity map 了前 4GB, 超出范围的帧缓冲不可用 */
            if (addr >= 0x100000000ULL) return -1;
            if ((uint64_t)pitch * height > 0x100000000ULL - addr) return -1;

            g_fb.addr       = addr;
            g_fb.width      = width;
            g_fb.height     = height;
            g_fb.pitch      = pitch;
            g_fb.bpp        = bpp;
            g_fb.red_pos    = tag[32];
            g_fb.red_size   = tag[33];
            g_fb.green_pos  = tag[34];
            g_fb.green_size = tag[35];
            g_fb.blue_pos   = tag[36];
            g_fb.blue_size  = tag[37];
            g_fb.valid      = 1;
            g_fb_ptr        = &g_fb;
            return 0;
        }

        tag += (size + 7u) & ~7u;
    }

    return -1;
}

int WJZKernel_fb_init_software(void) {
    return WJZKernel_fb_init_raw((uint64_t)(uintptr_t)g_soft_fb, 1024 * 4,
                                 1024, 768, 32,
                                 16, 8, 8, 8, 0, 8);
}

WJZKernel_FB *WJZKernel_fb_get(void) {
    return g_fb_ptr;
}

void WJZKernel_fb_putpixel(uint32_t x, uint32_t y, uint32_t rgb) {
    WJZKernel_FB *fb = g_fb_ptr;
    volatile uint8_t *row;
    uint32_t pixel;

    if (!fb || !fb->valid) return;
    if (x >= fb->width || y >= fb->height) return;

    fb_mark_dirty(x, y, 1, 1);
    row = (volatile uint8_t *)(uintptr_t)fb->addr +
          (uint64_t)y * fb->pitch;
    pixel = pack_rgb(fb, rgb);

    if (fb->bpp == 32) {
        *(volatile uint32_t *)(row + (uint64_t)x * 4) = pixel;
    } else if (fb->bpp == 24) {
        volatile uint8_t *p = row + (uint64_t)x * 3;
        p[0] = (uint8_t)(pixel & 0xFF);
        p[1] = (uint8_t)((pixel >> 8) & 0xFF);
        p[2] = (uint8_t)((pixel >> 16) & 0xFF);
    }
}

/* 读取一个像素, 返回 0x00RRGGBB; 越界或未初始化返回 0 */
uint32_t WJZKernel_fb_getpixel(uint32_t x, uint32_t y) {
    WJZKernel_FB *fb = g_fb_ptr;
    volatile uint8_t *row;
    uint32_t pixel;

    if (!fb || !fb->valid) return 0;
    if (x >= fb->width || y >= fb->height) return 0;

    row = (volatile uint8_t *)(uintptr_t)fb->addr +
          (uint64_t)y * fb->pitch;

    if (fb->bpp == 32) {
        pixel = *(volatile uint32_t *)(row + (uint64_t)x * 4);
    } else if (fb->bpp == 24) {
        volatile uint8_t *p = row + (uint64_t)x * 3;
        pixel = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
    } else {
        return 0;
    }

    return unpack_rgb(fb, pixel);
}

void WJZKernel_fb_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                       uint32_t rgb) {
    WJZKernel_FB *fb = g_fb_ptr;
    uint32_t dy, dx;

    if (!fb || !fb->valid) return;
    if (x >= fb->width || y >= fb->height) return;

    if (w > fb->width - x)  w = fb->width - x;
    if (h > fb->height - y) h = fb->height - y;
    if (w == 0 || h == 0) return;
    fb_mark_dirty(x, y, w, h);

    /* 颜色只打包一次。
     * 以前是每像素调一次 putpixel: 函数调用 + 边界检查 + pack_rgb 全都在
     * 内层循环里, 清一次屏 (1024x768 ≈ 78 万像素) 要几十毫秒 —— 长输出
     * 每滚一行都要清一行, 慢的就是这里。 */
    uint32_t pixel = pack_rgb(fb, rgb);

    for (dy = 0; dy < h; dy++) {
        volatile uint8_t *row = (volatile uint8_t *)(uintptr_t)fb->addr +
                                (uint64_t)(y + dy) * fb->pitch;
        if (fb->bpp == 32) {
            volatile uint32_t *p = (volatile uint32_t *)(void *)row + x;
            for (dx = 0; dx < w; dx++) p[dx] = pixel;
        } else {                                   /* 24bpp */
            volatile uint8_t *p = row + (uint64_t)x * 3;
            for (dx = 0; dx < w; dx++) {
                p[0] = (uint8_t)(pixel & 0xFF);
                p[1] = (uint8_t)((pixel >> 8) & 0xFF);
                p[2] = (uint8_t)((pixel >> 16) & 0xFF);
                p += 3;
            }
        }
    }
}

/* 把一块区域整体压暗 (num/den): 弹窗后面的页面用它, 不然白底弹窗
 * 浮在同样亮的页面上, 分不出哪个是"当前能点的"。 */
void WJZKernel_fb_dim(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                      uint32_t num, uint32_t den) {
    WJZKernel_FB *fb = g_fb_ptr;

    if (!fb || !fb->valid || den == 0) return;
    if (x >= fb->width || y >= fb->height) return;
    if (w > fb->width - x)  w = fb->width - x;
    if (h > fb->height - y) h = fb->height - y;
    if (w == 0 || h == 0) return;
    fb_mark_dirty(x, y, w, h);

    for (uint32_t dy = 0; dy < h; dy++) {
        volatile uint8_t *row = (volatile uint8_t *)(uintptr_t)fb->addr +
                                (uint64_t)(y + dy) * fb->pitch;
        for (uint32_t dx = 0; dx < w; dx++) {
            uint32_t rgb;
            if (fb->bpp == 32) {
                volatile uint32_t *p = (volatile uint32_t *)(void *)row;
                rgb = unpack_rgb(fb, p[x + dx]);
            } else if (fb->bpp == 24) {
                volatile uint8_t *p = row + (uint64_t)(x + dx) * 3;
                uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                             ((uint32_t)p[2] << 16);
                rgb = unpack_rgb(fb, v);
            } else {
                return;
            }
            uint32_t r = (((rgb >> 16) & 0xFF) * num) / den;
            uint32_t g = (((rgb >> 8)  & 0xFF) * num) / den;
            uint32_t b = (( rgb        & 0xFF) * num) / den;
            uint32_t pixel = pack_rgb(fb, (r << 16) | (g << 8) | b);
            if (fb->bpp == 32) {
                volatile uint32_t *p = (volatile uint32_t *)(void *)row;
                p[x + dx] = pixel;
            } else {
                volatile uint8_t *p = row + (uint64_t)(x + dx) * 3;
                p[0] = (uint8_t)(pixel & 0xFF);
                p[1] = (uint8_t)((pixel >> 8) & 0xFF);
                p[2] = (uint8_t)((pixel >> 16) & 0xFF);
            }
        }
    }
}

/* ── 动画背景快照 (最多 1024x768x32) ── */
#define WB_BG_MAX_W 1024u
#define WB_BG_MAX_H 768u
/* 每行单独 1 页（4KB，正好 1024 个 32 位像素）；buddy 最大只给 1MB，按行存最省事 */
static uint32_t *g_wb_bg_rows[WB_BG_MAX_H];
static uint32_t *g_wb_home_rows[WB_BG_MAX_H];

static int fb_save_buf(uint32_t **rows) {
    WJZKernel_FB *fb = g_fb_ptr;
    if (!fb || !fb->valid || fb->bpp != 32) return -1;
    if (fb->width > WB_BG_MAX_W || fb->height > WB_BG_MAX_H) return -1;
    if (!rows) return -1;
    for (uint32_t y = 0; y < fb->height; y++) {
        if (!rows[y]) {
            rows[y] = (uint32_t *)WJZKernel_mm_alloc_pages(0);
            if (!rows[y]) return -1;
        }
        volatile uint32_t *src = (volatile uint32_t *)(uintptr_t)fb->addr +
                                 (uint64_t)y * (fb->pitch / 4u);
        uint32_t *dst = rows[y];
        for (uint32_t x = 0; x < fb->width; x++) dst[x] = src[x];
    }
    return 0;
}

static void fb_copy_rect_from(uint32_t **rows, uint32_t x, uint32_t y,
                              uint32_t w, uint32_t h) {
    WJZKernel_FB *fb = g_fb_ptr;
    if (!fb || !fb->valid || fb->bpp != 32 || !rows) return;
    if (x >= fb->width || y >= fb->height) return;
    if (w > fb->width - x)  w = fb->width - x;
    if (h > fb->height - y) h = fb->height - y;
    if (w == 0 || h == 0) return;
    fb_mark_dirty(x, y, w, h);
    for (uint32_t dy = 0; dy < h; dy++) {
        const uint32_t *src = rows[y + dy];
        if (!src) continue;
        volatile uint32_t *dst = (volatile uint32_t *)(uintptr_t)fb->addr +
                                 (uint64_t)(y + dy) * (fb->pitch / 4u);
        for (uint32_t dx = 0; dx < w; dx++) dst[x + dx] = src[x + dx];
    }
}

int WJZKernel_fb_bg_save(void) { return fb_save_buf(g_wb_bg_rows); }
void WJZKernel_fb_bg_restore(void) {
    WJZKernel_FB *fb = g_fb_ptr;
    if (!fb || !fb->valid) return;
    fb_copy_rect_from(g_wb_bg_rows, 0, 0, fb->width, fb->height);
}
void WJZKernel_fb_bg_restore_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    fb_copy_rect_from(g_wb_bg_rows, x, y, w, h);
}
int WJZKernel_fb_home_save(void) { return fb_save_buf(g_wb_home_rows); }
int WJZKernel_fb_home_restore(void) {
    WJZKernel_FB *fb = g_fb_ptr;
    if (!fb || !fb->valid || fb->bpp != 32) return -1;
    if (fb->width > WB_BG_MAX_W || fb->height > WB_BG_MAX_H) return -1;
    fb_copy_rect_from(g_wb_home_rows, 0, 0, fb->width, fb->height);
    return 0;
}

void WJZKernel_fb_blit_1bpp(uint32_t x, uint32_t y, const uint8_t *glyph,
                            uint32_t gw, uint32_t gh,
                            uint32_t fg, uint32_t bg) {
    WJZKernel_FB *fb = g_fb_ptr;
    uint32_t stride, gy, gx;

    if (!fb || !fb->valid || !glyph || gw == 0 || gh == 0) return;
    fb_mark_dirty(x, y, gw, gh);

    /* 前景/背景同样只打包一次: 每个字符原来要 pack 128 次 */
    uint32_t fgp = pack_rgb(fb, fg);
    uint32_t bgp = pack_rgb(fb, bg);
    stride = (gw + 7) / 8;

    for (gy = 0; gy < gh; gy++) {
        uint32_t py = y + gy;
        if (py >= fb->height) break;

        const uint8_t *src = glyph + gy * stride;
        volatile uint8_t *row = (volatile uint8_t *)(uintptr_t)fb->addr +
                                (uint64_t)py * fb->pitch;

        for (gx = 0; gx < gw; gx++) {
            uint32_t px = x + gx;
            if (px >= fb->width) break;

            uint8_t bit = (uint8_t)(src[gx >> 3] & (0x80 >> (gx & 7)));
            uint32_t pixel = bit ? fgp : bgp;

            if (fb->bpp == 32) {
                ((volatile uint32_t *)(void *)row)[px] = pixel;
            } else {
                volatile uint8_t *p = row + (uint64_t)px * 3;
                p[0] = (uint8_t)(pixel & 0xFF);
                p[1] = (uint8_t)((pixel >> 8) & 0xFF);
                p[2] = (uint8_t)((pixel >> 16) & 0xFF);
            }
        }
    }
}

/* 把 sw x sh 的 RGB565 小端位图缩放铺到目标矩形 (dx,dy,dw,dh)。
 * 单线程内核上下文，全程整数定点，不用浮点；源索引严格 clamp，绝不越界读 src。 */
void WJZKernel_fb_blit_565(int dx, int dy, int dw, int dh, const uint8_t *src,
                           int sw, int sh, int smooth) {
    WJZKernel_FB *fb = g_fb_ptr;
    int x0, y0, x1, y1;

    if (!fb || !fb->valid || !src) return;
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;

    /* 目标矩形裁剪到屏内 [0,width)x[0,height)；源映射仍按原始 dw/dh 对齐 */
    x0 = dx; y0 = dy; x1 = dx + dw; y1 = dy + dh;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)fb->width)  x1 = (int)fb->width;
    if (y1 > (int)fb->height) y1 = (int)fb->height;
    if (x1 <= x0 || y1 <= y0) return;
    fb_mark_dirty((uint32_t)x0, (uint32_t)y0,
                  (uint32_t)(x1 - x0), (uint32_t)(y1 - y0));

    for (int iy = y0; iy < y1; iy++) {
        volatile uint8_t *row = (volatile uint8_t *)(uintptr_t)fb->addr +
                                (uint64_t)iy * fb->pitch;
        for (int ix = x0; ix < x1; ix++) {
            uint32_t rgb;

            if (smooth == 0) {
                /* 最近邻：中心对齐取整，索引 clamp 到源图范围内 */
                int sx = (int)(((long)(2 * (ix - dx) + 1) * sw) / (2L * dw));
                int sy = (int)(((long)(2 * (iy - dy) + 1) * sh) / (2L * dh));
                if (sx < 0) sx = 0; else if (sx > sw - 1) sx = sw - 1;
                if (sy < 0) sy = 0; else if (sy > sh - 1) sy = sh - 1;
                uint32_t idx = (uint32_t)sy * (uint32_t)sw + (uint32_t)sx;
                uint32_t v = (uint32_t)src[idx * 2u] |
                             ((uint32_t)src[idx * 2u + 1u] << 8);
                rgb = fb565_unpack(v);
            } else {
                /* 双线性：8 位小数定点，中心对齐 */
                int fx = (int)(((long)(2 * (ix - dx) + 1) * sw * 256L) / (2L * dw)) - 128;
                int fy = (int)(((long)(2 * (iy - dy) + 1) * sh * 256L) / (2L * dh)) - 128;
                int fxmax = (sw - 1) * 256, fymax = (sh - 1) * 256;
                if (fx < 0) fx = 0; else if (fx > fxmax) fx = fxmax;
                if (fy < 0) fy = 0; else if (fy > fymax) fy = fymax;
                uint32_t xa = (uint32_t)(fx >> 8), xb = xa + 1;
                uint32_t ya = (uint32_t)(fy >> 8), yb = ya + 1;
                if (xb > (uint32_t)(sw - 1)) xb = (uint32_t)(sw - 1);
                if (yb > (uint32_t)(sh - 1)) yb = (uint32_t)(sh - 1);
                uint32_t wx = (uint32_t)(fx & 255), wy = (uint32_t)(fy & 255);

                /* 四个样本（左上/右上/左下/右下）的 8 位通道 */
                uint32_t ra[4], ga[4], ba[4];
                for (int k = 0; k < 4; k++) {
                    uint32_t sx = (k & 1) ? xb : xa;
                    uint32_t sy = (k & 2) ? yb : ya;
                    uint32_t idx = sy * (uint32_t)sw + sx;
                    uint32_t v = (uint32_t)src[idx * 2u] |
                                 ((uint32_t)src[idx * 2u + 1u] << 8);
                    uint32_t s = fb565_unpack(v);
                    ra[k] = (s >> 16) & 0xFF;
                    ga[k] = (s >> 8)  & 0xFF;
                    ba[k] =  s        & 0xFF;
                }
                /* 先 x 方向两行插值，再 y 方向；两级各右移 8 位 */
                uint32_t r0 = ra[0] * (256u - wx) + ra[1] * wx;
                uint32_t r1 = ra[2] * (256u - wx) + ra[3] * wx;
                uint32_t g0 = ga[0] * (256u - wx) + ga[1] * wx;
                uint32_t g1 = ga[2] * (256u - wx) + ga[3] * wx;
                uint32_t b0 = ba[0] * (256u - wx) + ba[1] * wx;
                uint32_t b1 = ba[2] * (256u - wx) + ba[3] * wx;
                uint32_t r = (r0 * (256u - wy) + r1 * wy) >> 16;
                uint32_t g = (g0 * (256u - wy) + g1 * wy) >> 16;
                uint32_t b = (b0 * (256u - wy) + b1 * wy) >> 16;
                rgb = (r << 16) | (g << 8) | b;
            }

            uint32_t pixel = pack_rgb(fb, rgb);
            if (fb->bpp == 32) {
                ((volatile uint32_t *)(void *)row)[ix] = pixel;
            } else {                                   /* 24bpp */
                volatile uint8_t *p = row + (uint64_t)ix * 3;
                p[0] = (uint8_t)(pixel & 0xFF);
                p[1] = (uint8_t)((pixel >> 8) & 0xFF);
                p[2] = (uint8_t)((pixel >> 16) & 0xFF);
            }
        }
    }
}

void WJZKernel_fb_scroll_up_region(uint32_t y0, uint32_t h, uint32_t pixels) {
    WJZKernel_FB *fb = g_fb_ptr;
    volatile uint8_t *base;
    uint32_t rows, y;
    uint32_t row_bytes;

    if (!fb || !fb->valid || pixels == 0) return;
    if (y0 >= fb->height) return;
    if (h > fb->height - y0) h = fb->height - y0;
    fb_mark_dirty(0, y0, fb->width, h);

    if (pixels >= h) {
        WJZKernel_fb_fill(0, y0, fb->width, h, 0);
        return;
    }

    base = (volatile uint8_t *)(uintptr_t)fb->addr;
    rows = h - pixels;

    /* 只搬"有效像素"那一段, pitch 尾巴上的填充不动。
     * 关键是别再逐字节循环: 一屏 1024x744x4 ≈ 3MB, 逐字节搬一趟在
     * 纯软件渲染里就是每滚一行卡一下; memcpy 走 rep movsb, 快一个量级。 */
    row_bytes = fb->width * (uint32_t)(fb->bpp / 8);

    for (y = 0; y < rows; y++) {
        volatile uint8_t *dst = base + (uint64_t)(y0 + y) * fb->pitch;
        volatile uint8_t *src = base + (uint64_t)(y0 + y + pixels) * fb->pitch;

        /* 向上搬运, 目标地址始终低于源地址, 顺序复制不会互相覆盖 */
        memcpy((void *)(uintptr_t)dst, (const void *)(uintptr_t)src, row_bytes);
    }

    WJZKernel_fb_fill(0, y0 + rows, fb->width, pixels, 0);
}

void WJZKernel_fb_scroll_up(uint32_t pixels) {
    WJZKernel_FB *fb = g_fb_ptr;
    if (!fb || !fb->valid) return;
    WJZKernel_fb_scroll_up_region(0, fb->height, pixels);
}
