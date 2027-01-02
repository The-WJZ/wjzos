/*
 * img_decode.h —— WJZOS 无 libc 依赖的静态图像解码模块接口
 *
 * 支持:
 *   PNG  : 8 位, 非隔行; 灰度 / RGB / 调色板 / 灰度+alpha / RGBA (alpha 丢弃)
 *   JPEG : baseline (SOF0), 8 位, 灰度或 3 分量 YCbCr, 任意 H/V 采样因子
 *   BMP  : 24 / 32 位未压缩
 *
 * 解码结果直接等比缩小为 RGB565 (小端内存即普通 unsigned short 赋值) 画布。
 * 本模块不分配堆内存, 不依赖 stdio / malloc / math / 浮点。
 *
 * 不支持 (传入会返回 0):
 *   progressive JPEG (SOF2) 及其它非 baseline SOF 变体
 *   WebP / AVIF / GIF / TIFF
 *   PNG 隔行(Adam7)、位深 <8 或 16 位、真彩色 16 位
 */
#ifndef WJZ_IMG_DECODE_H
#define WJZ_IMG_DECODE_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 探测图像固有像素尺寸 (不完整解码)。
 * data/len: 输入图像字节。
 * 成功返回格式编号: 1=PNG, 2=JPEG, 3=BMP; 并写出 *w,*h。
 * 失败/非法/截断返回 0, 不写 *w,*h。
 */
int wjz_img_probe(const unsigned char *data, int len, int *w, int *h);

/*
 * 解码并等比缩小到不超过 max_w x max_h 的 RGB565 画布。
 *
 * data/len : 输入图像字节。
 * max_w/max_h: 输出画布上限 (必须 >= 1)。
 * out      : 输出像素缓冲; 每像素 unsigned short:
 *            ((r>>3)<<11)|((g>>2)<<5)|(b>>3) (小端内存即正常 C 赋值)。
 * out_cap  : out 可容纳的像素个数 (ow*oh <= out_cap)。
 * ow/oh   : 成功时写出实际输出尺寸 (保持源宽高比, <= max_w/max_h, >= 1x1)。
 *
 * 成功返回 1; 失败返回 0 (不写越界, 不保证 out 内容)。
 */
int wjz_img_decode_rgb565(const unsigned char *data, int len,
                          int max_w, int max_h,
                          unsigned short *out, int out_cap,
                          int *ow, int *oh);

#ifdef __cplusplus
}
#endif

#endif /* WJZ_IMG_DECODE_H */
