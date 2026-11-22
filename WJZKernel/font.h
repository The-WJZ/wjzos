/*
 * font.h - 内嵌 8x16 ASCII / 16x16 GB2312 点阵字体接口
 *
 * 数据由 tools/genfont.ps1 生成，font.S 以 .incbin 嵌入 .rodata。
 * 本模块只提供字模查询，不涉及任何屏幕/渲染逻辑。
 */

#ifndef WJZKERNEL_FONT_H
#define WJZKERNEL_FONT_H

#include <stdint.h>

/* 校验一次字体 blob，成功返回 0，损坏返回 -1。可重复调用。 */
int WJZKernel_font_init(void);

/*
 * 取 ASCII 字模：8x16，1bpp，每行 1 字节，MSB 为最左像素。
 * 共 16 字节；ch 不在 0x20..0x7E 或尚未初始化时返回 NULL。
 */
const uint8_t *WJZKernel_font_ascii(uint8_t ch);

/*
 * 取 Unicode 码点对应的 CJK 字模：16x16，1bpp，每行 2 字节，MSB 在前。
 * 共 32 字节；码点不存在或尚未初始化时返回 NULL。
 */
const uint8_t *WJZKernel_font_cjk(uint32_t codepoint);

#endif /* WJZKERNEL_FONT_H */
