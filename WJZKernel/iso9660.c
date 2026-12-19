/*
 * iso9660.c — 只读 ISO9660 路径查找 (支持 xorriso 的 partition_offset)
 *
 * 混合 ISO 的卷描述符不一定在 2048*16: mkhybrid.sh 用 -partition_offset 16,
 * 文件系统前面多了 16 个 2048 字节扇区, 所以先扫描 16..64 找 PVD
 * (type=1, "CD001"), 之后所有 extent 都相对这个卷起点。
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

#define ISO_SEC 2048

static int g_pvd = -1;      /* PVD 绝对扇区 (通常是 16) */

static int iso_read_abs(uint32_t sec, void *buf) {
    int dev = WJZKernel_blk_boot_dev();
    if (dev < 0) return -1;
    return WJZKernel_blk_read_dev(dev, (uint64_t)sec * 4, buf, 4);
}

/* 目录 extent 是绝对扇区 (xorriso 的 partition_offset 不改卷内编号) */
static int iso_read_rel(uint32_t sec, void *buf) {
    return iso_read_abs(sec, buf);
}

static int iso_find_base(void) {
    if (g_pvd >= 0) return 0;
    uint8_t sec[ISO_SEC];
    for (uint32_t s = 16; s < 80; s++) {
        if (iso_read_abs(s, sec) != 0) return -1;
        if (sec[0] == 1 && memcmp(sec + 1, "CD001", 5) == 0) {
            g_pvd = (int)s;
            return 0;
        }
    }
    return -1;
}

static int name_eq(const uint8_t *name, uint32_t nlen, const char *want) {
    uint32_t n = nlen;
    for (uint32_t i = 0; i + 1 < n; i++) {
        if (name[i] == ';') { n = i; break; }
    }
    /* xorriso 对无扩展名的文件写成 "SLOT.;1", 去掉末尾的点 */
    if (n > 0 && name[n - 1] == '.') n--;
    uint32_t w = (uint32_t)strlen(want);
    if (n != w) return 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t a = name[i];
        char b = want[i];
        if (a >= 'a' && a <= 'z') a = (uint8_t)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != (uint8_t)b) return 0;
    }
    return 1;
}

static int iso_dir_lookup(uint32_t dir_lba, uint32_t dir_size, const char *name,
                          uint32_t *out_lba, uint32_t *out_size, int *out_dir) {
    uint8_t sec[ISO_SEC];
    uint32_t sectors = (dir_size + ISO_SEC - 1) / ISO_SEC;
    for (uint32_t s = 0; s < sectors; s++) {
        if (iso_read_rel(dir_lba + s, sec) != 0) return -1;
        uint32_t off = 0;
        while (off < ISO_SEC) {
            uint8_t len = sec[off];
            if (len == 0) break;
            if (off + len > ISO_SEC || len < 34) return -1;
            uint8_t flags = sec[off + 25];
            uint8_t nlen  = sec[off + 32];
            if (33u + nlen <= len) {
                const uint8_t *nm = sec + off + 33;
                if (name_eq(nm, nlen, name)) {
                    uint32_t lba = (uint32_t)sec[off + 2] |
                                   ((uint32_t)sec[off + 3] << 8) |
                                   ((uint32_t)sec[off + 4] << 16) |
                                   ((uint32_t)sec[off + 5] << 24);
                    uint32_t sz  = (uint32_t)sec[off + 10] |
                                   ((uint32_t)sec[off + 11] << 8) |
                                   ((uint32_t)sec[off + 12] << 16) |
                                   ((uint32_t)sec[off + 13] << 24);
                    *out_lba = lba;
                    *out_size = sz;
                    if (out_dir) *out_dir = (flags & 2) ? 1 : 0;
                    return 0;
                }
            }
            off += len;
        }
    }
    return -1;
}

int WJZKernel_iso_find(const char *path, uint32_t *out_lba, uint32_t *out_size) {
    if (!path || !out_lba || !out_size) return -1;
    if (WJZKernel_blk_boot_dev() < 0) return -1;
    if (iso_find_base() != 0) return -1;

    uint8_t pvd[ISO_SEC];
    if (iso_read_abs((uint32_t)g_pvd, pvd) != 0) return -1;

    uint32_t cur_lba = (uint32_t)pvd[156 + 2] | ((uint32_t)pvd[156 + 3] << 8) |
                       ((uint32_t)pvd[156 + 4] << 16) | ((uint32_t)pvd[156 + 5] << 24);
    uint32_t cur_size = (uint32_t)pvd[156 + 10] | ((uint32_t)pvd[156 + 11] << 8) |
                        ((uint32_t)pvd[156 + 12] << 16) | ((uint32_t)pvd[156 + 13] << 24);

    const char *p = path;
    while (*p == '/') p++;
    char comp[64];

    while (*p) {
        int n = 0;
        while (p[n] && p[n] != '/' && n < (int)sizeof(comp) - 1) {
            comp[n] = p[n];
            n++;
        }
        comp[n] = '\0';
        p += n;
        while (*p == '/') p++;

        uint32_t nl, ns;
        int is_dir = 0;
        if (iso_dir_lookup(cur_lba, cur_size, comp, &nl, &ns, &is_dir) != 0)
            return -1;

        if (*p) {
            if (!is_dir) return -1;
            cur_lba = nl;
            cur_size = ns;
        } else {
            *out_lba = nl;                     /* 绝对扇区, 方便原地写 */
            *out_size = ns;
            return 0;
        }
    }
    return -1;
}

/* 读绝对扇区处的文件内容 */
int WJZKernel_iso_read(uint32_t lba, uint32_t size, uint32_t off, void *buf, uint32_t len) {
    if (off > size) return -1;
    if (off + len > size) len = size - off;
    uint8_t sec[ISO_SEC];
    uint8_t *out = (uint8_t *)buf;
    while (len > 0) {
        uint32_t cur = lba + off / ISO_SEC;
        uint32_t o = off % ISO_SEC;
        if (iso_read_abs(cur, sec) != 0) return -1;
        uint32_t n = ISO_SEC - o;
        if (n > len) n = len;
        memcpy(out, sec + o, n);
        out += n;
        len -= n;
        off += n;
    }
    return 0;
}
