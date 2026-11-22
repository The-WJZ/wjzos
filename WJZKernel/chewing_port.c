/*
 * chewing_port.c — libchewing 的"平台层"在内核里的实现
 *
 * 上游 src/porting_layer/ 是给 POSIX/Windows 用的 (mmap 文件、stat、
 * 环境变量), 内核里全用不上。这里重新实现同样的接口:
 *
 *   - 词库/索引/pinyin.tab/symbols.dat/swkb.dat 全部嵌在内核镜像里
 *     (见 chewing_data.S), 所以 plat_mmap_* 直接把指针给出去
 *   - 路径查找按"文件名"匹配嵌入表, 目录一律当作 "/"
 *   - asprintf 走内核自己的 vsnprintf + malloc
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <unistd.h>

#include "plat_types.h"
#include "plat_mmap.h"
#include "plat_path.h"

#include "WJZKernel.h"

extern const unsigned char *wjz_embed_lookup(const char *path, size_t *len);

/* ── 路径 ───────────────────────────────────────────────────── */

int get_search_path(char *path, size_t path_len) {
    if (!path || path_len < 2) return -1;
    path[0] = '/';
    path[1] = '\0';
    return 0;
}

int asprintf(char **strp, const char *fmt, ...) {
    va_list ap;
    char tmp[512];

    va_start(ap, fmt);
    int len = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);

    if (len < 0) return -1;
    char *buf = malloc((size_t)len + 1);
    if (!buf) return -1;
    memcpy(buf, tmp, (size_t)len + 1);
    *strp = buf;
    return len;
}

static int all_files_readable(const char *dir, const char *const *files) {
    char buf[512];
    for (int i = 0; files[i]; i++) {
        snprintf(buf, sizeof buf, "%s/%s", dir, files[i]);
        if (access(buf, R_OK) != 0) return 0;
    }
    return 1;
}

int find_path_by_files(const char *search_path, const char *const *files,
                       char *output, size_t output_len) {
    char copy[512];
    if (!search_path || !files || !output || output_len == 0) return -1;

    size_t n = strlen(search_path);
    if (n >= sizeof copy) n = sizeof copy - 1;
    memcpy(copy, search_path, n);
    copy[n] = '\0';

    char *save = NULL;
    for (char *dir = strtok_r(copy, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        if (!*dir) dir = "/";
        if (all_files_readable(dir, files)) {
            snprintf(output, output_len, "%s", dir);
            return 0;
        }
    }
    return -1;
}

/* ── mmap 垫片: 直接把嵌入数据的指针给出去 ─────────────────── */

#define MMAP_FD_MAGIC 0x5A5A5A5A

void plat_mmap_set_invalid(plat_mmap *handle) {
    if (!handle) return;
    handle->fd = -1;
    handle->address = NULL;
    handle->sizet = 0;
    handle->fAccessAttr = 0;
}

int plat_mmap_is_valid(plat_mmap *handle) {
    return handle && handle->fd == MMAP_FD_MAGIC && handle->address != NULL;
}

size_t plat_mmap_create(plat_mmap *handle, const char *file, int fileAttr) {
    if (!handle || !file) return 0;

    size_t len = 0;
    const unsigned char *p = wjz_embed_lookup(file, &len);
    if (!p) return 0;

    handle->fd = MMAP_FD_MAGIC;
    handle->address = (void *)p;
    handle->sizet = len;
    handle->fAccessAttr = fileAttr;
    return len;
}

void *plat_mmap_set_view(plat_mmap *handle, size_t *offset, size_t *size) {
    if (!plat_mmap_is_valid(handle)) return NULL;
    if (offset) *offset = 0;
    if (size) *size = handle->sizet;
    return handle->address;
}

void plat_mmap_close(plat_mmap *handle) {
    plat_mmap_set_invalid(handle);
}

void plat_mmap_unmap(plat_mmap *handle) {
    plat_mmap_set_invalid(handle);
}

unsigned int plat_mmap_get_page_size(void) { return 4096; }
unsigned int plat_mmap_get_alloc_granularity(void) { return 4096; }

