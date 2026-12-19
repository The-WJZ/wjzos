/*
 * cursor.h — 鼠标指针 (图形模式)
 *
 * 只有帧缓冲可用时才有指针; VGA 文本模式没有硬件光标形状, 直接不显示。
 */

#ifndef WJZKERNEL_CURSOR_H
#define WJZKERNEL_CURSOR_H

#include <stdint.h>

/* 在屏幕中央显示指针; 无帧缓冲时什么也不做 */
void WJZKernel_cursor_init(void);

/* 相对移动 (PS/2 增量: dx 向右为正, dy 向上为正) */
void WJZKernel_cursor_move(int32_t dx, int32_t dy);

/* 绝对定位 (USB 数位板/触控: 直接把指针搬到屏幕坐标 cx,cy 处) */
void WJZKernel_cursor_set(int32_t cx, int32_t cy);

/* 画文字前把指针下面的背景恢复, 画完再放回去 */
void WJZKernel_cursor_hide(void);
void WJZKernel_cursor_show(void);

/* 不动位置, 重新取一次底下的像素再画 —— 界面整块重绘过之后用它。
 * show 会先把旧快照贴回去, 底图变了就会留下一个方块; refresh 不会。 */
void WJZKernel_cursor_refresh(void);

/* 当前指针位置 (左上角像素坐标), 没有指针时返回 0 */
int WJZKernel_cursor_position(int32_t *x, int32_t *y);

/* 这个矩形会不会盖到指针?
 * 控制台用它决定要不要在写字符/滚动前后隐藏指针 —— 指针在别处时根本
 * 不用管, 每字符都 hide+show 等于每个字符多画两遍 14x14 的圆。 */
int WJZKernel_cursor_overlaps_rect(int32_t x, int32_t y, int32_t w, int32_t h);

/* 指针当前是否画在屏幕上 (已隐藏/没有帧缓冲时为 0) */
int WJZKernel_cursor_is_visible(void);

#endif
