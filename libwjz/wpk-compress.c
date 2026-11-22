#define _GNU_SOURCE
#include "wpk-compress.h"
#include <string.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#ifdef HAVE_ZSTD
#include <zstd.h>
#endif

#ifdef HAVE_LZMA
#include <lzma.h>
#endif

#define MAGIC_ZSTD "ZSTD"
#define MAGIC_ZLIB "ZLIB"
#define MAGIC_7Z__ "7Z__"
#define MAGIC_LEN  4

/* ─── 通用压缩 (zstd → zlib 回退) ─── */

uint8_t *wpk_compress(const uint8_t *data, size_t data_len, size_t *out_len) {
#ifdef HAVE_ZSTD
    size_t bound = ZSTD_compressBound(data_len);
    uint8_t *out = malloc(MAGIC_LEN + bound);
    if (!out) return NULL;
    size_t compressed = ZSTD_compress(out + MAGIC_LEN, bound, data, data_len, 19);
    if (!ZSTD_isError(compressed)) {
        memcpy(out, MAGIC_ZSTD, MAGIC_LEN);
        *out_len = MAGIC_LEN + compressed;
        return out;
    }
    free(out);
#endif
    uLongf zlib_bound = compressBound(data_len);
    uint8_t *zlib_out = malloc(MAGIC_LEN + zlib_bound);
    if (!zlib_out) return NULL;
    int rc = compress2(zlib_out + MAGIC_LEN, &zlib_bound, data, data_len, Z_BEST_COMPRESSION);
    if (rc != Z_OK) { free(zlib_out); return NULL; }
    memcpy(zlib_out, MAGIC_ZLIB, MAGIC_LEN);
    *out_len = MAGIC_LEN + zlib_bound;
    return zlib_out;
}

/* ─── 7-Zip (LZMA2) 压缩 ─── */

#ifdef HAVE_LZMA

uint8_t *wpk_compress_7z(const uint8_t *data, size_t data_len,
                           size_t *out_len, int level) {
    if (level < 1) level = 1;
    if (level > 9) level = 9;

    /* 预估输出大小: 原始大小 * 1.5 + 64KB 余量 */
    size_t cap = data_len + (data_len >> 1) + (64 * 1024);
    if (cap < data_len) cap = data_len * 2; /* 溢出保护 */

    uint8_t *out = malloc(MAGIC_LEN + cap);
    if (!out) return NULL;

    lzma_stream strm;
    memset(&strm, 0, sizeof(strm));
    lzma_options_lzma opt;

    /* 初始化 LZMA2 选项 */
    if (lzma_lzma_preset(&opt, (uint32_t)level)) {
        free(out);
        return NULL;
    }
    /* 使用 LZMA2 (而非 LZMA1) */
    lzma_filter filters[] = {
        { .id = LZMA_FILTER_LZMA2, .options = &opt },
        { .id = LZMA_VLI_UNKNOWN,  .options = NULL },
    };

    /* 初始化编码器 */
    lzma_ret ret = lzma_raw_encoder(&strm, filters);
    if (ret != LZMA_OK) {
        free(out);
        return NULL;
    }

    strm.next_in = data;
    strm.avail_in = data_len;
    strm.next_out = out + MAGIC_LEN;
    strm.avail_out = cap;

    /* 压缩 */
    ret = lzma_code(&strm, LZMA_FINISH);
    lzma_end(&strm);

    if (ret != LZMA_STREAM_END) {
        /* 输出缓冲区不够，重试更大的空间 */
        if (ret == LZMA_OK) {
            size_t used = strm.total_out;
            cap = used + (data_len >> 1) + (64 * 1024);
            uint8_t *tmp = realloc(out, MAGIC_LEN + cap);
            if (!tmp) { free(out); return NULL; }
            out = tmp;

            lzma_stream strm;
    memset(&strm, 0, sizeof(strm));
            ret = lzma_raw_encoder(&strm, filters);
            if (ret != LZMA_OK) { free(out); return NULL; }

            strm.next_in = data;
            strm.avail_in = data_len;
            strm.next_out = out + MAGIC_LEN;
            strm.avail_out = cap;

            ret = lzma_code(&strm, LZMA_FINISH);
            lzma_end(&strm);

            if (ret != LZMA_STREAM_END) { free(out); return NULL; }
        } else {
            free(out);
            return NULL;
        }
    }

    memcpy(out, MAGIC_7Z__, MAGIC_LEN);
    *out_len = MAGIC_LEN + strm.total_out;
    return out;
}

int wpk_is_7z(const uint8_t *data, size_t data_len) {
    return (data_len >= MAGIC_LEN && memcmp(data, MAGIC_7Z__, MAGIC_LEN) == 0);
}

#else /* !HAVE_LZMA */

uint8_t *wpk_compress_7z(const uint8_t *data, size_t data_len,
                           size_t *out_len, int level) {
    (void)data; (void)data_len; (void)out_len; (void)level;
    return NULL; /* liblzma 不可用 */
}

int wpk_is_7z(const uint8_t *data, size_t data_len) {
    return (data_len >= MAGIC_LEN && memcmp(data, MAGIC_7Z__, MAGIC_LEN) == 0);
}

#endif /* HAVE_LZMA */

/* ─── 通用解压 ─── */

uint8_t *wpk_decompress(const uint8_t *data, size_t data_len,
                         size_t *out_len, char **error) {
    if (data_len < MAGIC_LEN) {
        if (error) *error = strdup("压缩数据过短");
        return NULL;
    }
    const uint8_t *payload = data + MAGIC_LEN;
    size_t payload_len = data_len - MAGIC_LEN;

    /* ── ZSTD ── */
    if (memcmp(data, MAGIC_ZSTD, MAGIC_LEN) == 0) {
#ifdef HAVE_ZSTD
        unsigned long long raw_size = ZSTD_getFrameContentSize(payload, payload_len);
        if (raw_size == ZSTD_CONTENTSIZE_UNKNOWN || raw_size == ZSTD_CONTENTSIZE_ERROR)
            raw_size = payload_len * 4;
        uint8_t *out = malloc(raw_size);
        if (!out) { if (error) *error = strdup("内存不足"); return NULL; }
        size_t dec = ZSTD_decompress(out, raw_size, payload, payload_len);
        if (ZSTD_isError(dec)) {
            free(out);
            if (error) *error = strdup(ZSTD_getErrorName(dec));
            return NULL;
        }
        *out_len = dec;
        return out;
#else
        if (error) *error = strdup("需要 libzstd");
        return NULL;
#endif
    }

    /* ── 7Z (LZMA2) ── */
    if (memcmp(data, MAGIC_7Z__, MAGIC_LEN) == 0) {
#ifdef HAVE_LZMA
        size_t cap = payload_len * 4;
        if (cap < 4096) cap = 4096;
        uint8_t *out = malloc(cap);
        if (!out) { if (error) *error = strdup("内存不足"); return NULL; }

        lzma_stream strm;
        memset(&strm, 0, sizeof(strm));
        lzma_ret ret = lzma_stream_decoder(&strm, UINT64_MAX, 0);
        if (ret != LZMA_OK) {
            free(out);
            if (error) *error = strdup("LZMA 初始化失败");
            return NULL;
        }

        strm.next_in = payload;
        strm.avail_in = payload_len;
        strm.next_out = out;
        strm.avail_out = cap;

        while ((ret = lzma_code(&strm, LZMA_RUN)) == LZMA_OK) {
            size_t used = strm.total_out;
            cap *= 2;
            uint8_t *tmp = realloc(out, cap);
            if (!tmp) { lzma_end(&strm); free(out); if (error) *error = strdup("内存不足"); return NULL; }
            out = tmp;
            strm.next_out = out + used;
            strm.avail_out = cap - used;
        }
        lzma_end(&strm);

        if (ret != LZMA_STREAM_END) {
            free(out);
            if (error) *error = strdup("LZMA 解压失败");
            return NULL;
        }
        *out_len = strm.total_out;
        return out;
#else
        if (error) *error = strdup("需要 liblzma (xz-utils)");
        return NULL;
#endif
    }

    /* ── ZLIB ── */
    if (memcmp(data, MAGIC_ZLIB, MAGIC_LEN) == 0) {
        size_t cap = payload_len * 4;
        uint8_t *out = malloc(cap);
        if (!out) { if (error) *error = strdup("内存不足"); return NULL; }
        z_stream strm = {0};
        strm.next_in = (Bytef *)payload;
        strm.avail_in = payload_len;
        if (inflateInit(&strm) != Z_OK) {
            free(out); if (error) *error = strdup("zlib 初始化失败"); return NULL;
        }
        strm.next_out = out;
        strm.avail_out = cap;
        int rc;
        while ((rc = inflate(&strm, Z_NO_FLUSH)) == Z_OK) {
            size_t used = strm.total_out;
            cap *= 2;
            uint8_t *tmp = realloc(out, cap);
            if (!tmp) { inflateEnd(&strm); free(out); return NULL; }
            out = tmp;
            strm.next_out = out + used;
            strm.avail_out = cap - used;
        }
        inflateEnd(&strm);
        if (rc != Z_STREAM_END) { free(out); if (error) *error = strdup("zlib 解压失败"); return NULL; }
        *out_len = strm.total_out;
        return out;
    }

    /* ── 裸 zlib 数据 (无魔数，向后兼容) ── */
    {
        size_t cap = data_len * 4;
        uint8_t *out = malloc(cap);
        if (!out) return NULL;
        z_stream strm = {0};
        strm.next_in = (Bytef *)data;
        strm.avail_in = data_len;
        if (inflateInit(&strm) == Z_OK) {
            strm.next_out = out;
            strm.avail_out = cap;
            int rc = inflate(&strm, Z_FINISH);
            inflateEnd(&strm);
            if (rc == Z_STREAM_END) { *out_len = strm.total_out; return out; }
        }
        free(out);
    }
    if (error) *error = strdup("无法识别压缩格式");
    return NULL;
}
