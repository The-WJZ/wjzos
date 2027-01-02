/*
 * fb.h — WJZOS 线性帧缓冲接口
 *
 * 由 multiboot2 framebuffer tag (type 8) 初始化, 支持 32/24 bpp
 * direct RGB。屏幕坐标以像素为单位, 颜色为 0x00RRGGBB。
 */

#ifndef WJZKERNEL_FB_H
#define WJZKERNEL_FB_H

#include <stdint.h>

typedef struct {
    uint64_t addr;
    uint32_t width, height, pitch, bpp;
    uint8_t red_pos, red_size, green_pos, green_size, blue_pos, blue_size;
    int valid;
} WJZKernel_FB;

/* 解析 multiboot2 信息区; 找到可用 RGB 帧缓冲返回 0, 否则 -1 */
int WJZKernel_fb_init_from_multiboot2(const void *mb_info);

/* 直接按字段初始化 (multiboot1 的信息格式走这条) */
int WJZKernel_fb_init_raw(uint64_t addr, uint32_t pitch,
                          uint32_t width, uint32_t height, uint8_t bpp,
                          uint8_t red_pos, uint8_t red_size,
                          uint8_t green_pos, uint8_t green_size,
                          uint8_t blue_pos, uint8_t blue_size);

/* 无 VGA/无 multiboot 帧缓冲时的内存帧缓冲 (浏览器串口模式用) */
int WJZKernel_fb_init_software(void);

/* 已初始化的帧缓冲; 未初始化时返回 NULL */
WJZKernel_FB *WJZKernel_fb_get(void);

void WJZKernel_fb_putpixel(uint32_t x, uint32_t y, uint32_t rgb);
uint32_t WJZKernel_fb_getpixel(uint32_t x, uint32_t y);
/* 每次往帧缓冲画东西都会自增 (每帧截图用来判断画面有没有变) */
uint32_t WJZKernel_fb_generation(void);
void WJZKernel_fb_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb);

/* 1bpp MSB-first 位图, 行跨距 = (gw + 7) / 8 字节 */
void WJZKernel_fb_blit_1bpp(uint32_t x, uint32_t y, const uint8_t *glyph,
                            uint32_t gw, uint32_t gh,
                            uint32_t fg, uint32_t bg);

/* 把 sw x sh 的 RGB565 小端位图缩放铺到目标矩形 (dx,dy,dw,dh)。
 * smooth==0 最近邻；smooth!=0 双线性。索引全程 clamp，不会越界读 src。 */
void WJZKernel_fb_blit_565(int dx, int dy, int dw, int dh, const uint8_t *src,
                           int sw, int sh, int smooth);

/* 整屏上移 pixels 行, 底部用黑色填充 */
void WJZKernel_fb_scroll_up(uint32_t pixels);

/* 把一块区域按 num/den 压暗 (弹窗背景遮罩) */
void WJZKernel_fb_dim(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                      uint32_t num, uint32_t den);

/* 桌面动画用: 把当前 32bpp 帧缓冲快照到内核缓冲 / 从快照恢复(整屏或矩形) */
int  WJZKernel_fb_bg_save(void);
void WJZKernel_fb_bg_restore(void);
void WJZKernel_fb_bg_restore_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
int  WJZKernel_fb_home_save(void);
int  WJZKernel_fb_home_restore(void);

/* 只把 [y0, y0+h) 这块区域上移 pixels 行, 区域底部填黑;
 * 区域以外 (比如顶部标签栏) 一个像素都不动 */
void WJZKernel_fb_scroll_up_region(uint32_t y0, uint32_t h, uint32_t pixels);

#endif
