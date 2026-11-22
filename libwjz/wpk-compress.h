#ifndef WPK_COMPRESS_H
#define WPK_COMPRESS_H

#include <stddef.h>
#include <stdint.h>

/* ─── 压缩级别 ─── */
#define WPK_COMPRESS_FAST    1   /* 快速压缩 (低压缩比) */
#define WPK_COMPRESS_NORMAL  5   /* 默认平衡 */
#define WPK_COMPRESS_BEST    9   /* 最大压缩比 */

/* ─── 通用接口 ─── */

/**
 * 压缩数据 (自动选择 zstd → zlib 回退)。
 * 输出格式: 4字节魔数 + 压缩数据。
 * 调用者需 free() 返回值。
 */
uint8_t *wpk_compress(const uint8_t *data, size_t data_len, size_t *out_len);

/**
 * 解压数据 (自动根据魔数选择算法)。
 * 调用者需 free() 返回值。
 */
uint8_t *wpk_decompress(const uint8_t *data, size_t data_len,
                         size_t *out_len, char **error);

/* ─── 7-Zip (LZMA2) 专用接口 ─── */

/**
 * 使用 LZMA2 (7-Zip 内核) 压缩数据。
 * 输出格式: "7Z__" + LZMA2 压缩数据。
 * level: 1-9 (1=快速, 6=默认, 9=极限压缩)
 * 调用者需 free() 返回值。
 * 返回 NULL 表示失败 (liblzma 不可用或内存不足)。
 */
uint8_t *wpk_compress_7z(const uint8_t *data, size_t data_len,
                          size_t *out_len, int level);

/**
 * 判断压缩数据是否为 7z (LZMA2) 格式。
 */
int wpk_is_7z(const uint8_t *data, size_t data_len);

#endif
