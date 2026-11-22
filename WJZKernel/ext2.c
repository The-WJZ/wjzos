/*
 * ext2.c — 只读 ext2 (rev1) 文件系统
 *
 * 目标不是"完整 ext2", 而是把它接到 VFS 上, 让 `ls /mnt` / `cat
 * /mnt/file` 这类操作能真的从**磁盘**读数据 —— 这是这块内核第一次有
 * "重启之后东西还在"的文件系统。
 *
 * 支持:
 *   · 块大小 1024 / 2048 / 4096
 *   · 直接块 + 一级间接 + 二级间接 (三级间接文件极少见, 直接报错)
 *   · 目录遍历 / 路径解析 / 读文件
 * 不支持 (写挂载会直接返回 -1):
 *   · 写、创建、删除、符号链接解引用、扩展属性、大文件(>4GB)
 *
 * 所有 I/O 都走 WJZKernel_blk_read() (virtio-blk), 单位是 512 字节扇区。
 */

#include "WJZKernel.h"
#include <stdint.h>
#include <string.h>

#define EXT2_MAGIC            0xEF53
#define EXT2_SUPER_OFFSET     1024
#define EXT2_ROOT_INO         2
#define EXT2_MAX_BLOCK_SIZE   4096
#define EXT2_S_IFMT           0xF000
#define EXT2_S_IFDIR          0x4000

typedef struct __attribute__((packed)) {
    uint32_t s_inodes_count;
    uint32_t s_blocks_count;
    uint32_t s_r_blocks_count;
    uint32_t s_free_blocks_count;
    uint32_t s_free_inodes_count;
    uint32_t s_first_data_block;
    uint32_t s_log_block_size;
    uint32_t s_log_frag_size;
    uint32_t s_blocks_per_group;
    uint32_t s_frags_per_group;
    uint32_t s_inodes_per_group;
    uint32_t s_mtime;
    uint32_t s_wtime;
    uint16_t s_mnt_count;
    uint16_t s_max_mnt_count;
    uint16_t s_magic;
    uint16_t s_state;
    uint16_t s_errors;
    uint16_t s_minor_rev_level;
    uint32_t s_lastcheck;
    uint32_t s_checkinterval;
    uint32_t s_creator_os;
    uint32_t s_rev_level;
    uint16_t s_def_resuid;
    uint16_t s_def_resgid;
    uint32_t s_first_ino;
    uint16_t s_inode_size;
} ext2_super_t;

typedef struct __attribute__((packed)) {
    uint16_t i_mode;
    uint16_t i_uid;
    uint32_t i_size;
    uint32_t i_atime;
    uint32_t i_ctime;
    uint32_t i_mtime;
    uint32_t i_dtime;
    uint16_t i_gid;
    uint16_t i_links_count;
    uint32_t i_blocks;
    uint32_t i_flags;
    uint32_t i_osd1;
    uint32_t i_block[15];
    uint32_t i_generation;
    uint32_t i_file_acl;
    uint32_t i_size_high;
} ext2_inode_t;

typedef struct __attribute__((packed)) {
    uint32_t bg_block_bitmap;
    uint32_t bg_inode_bitmap;
    uint32_t bg_inode_table;
    uint16_t bg_free_blocks_count;
    uint16_t bg_free_inodes_count;
    uint16_t bg_used_dirs_count;
    uint16_t bg_pad;
    uint8_t  bg_reserved[12];
} ext2_gd_t;

static struct {
    int      ready;
    uint32_t block_size;
    uint32_t inodes_per_group;
    uint32_t inode_size;
    uint32_t first_data_block;
    uint32_t blocks_per_group;
    uint32_t group_count;
    uint32_t gd_block;          /* 块组描述符表起始块 */
    char     prefix[256];       /* 挂载点, 例如 "/mnt" */
} g_e2;

static uint8_t g_blk[EXT2_MAX_BLOCK_SIZE];

/* ── 基础 I/O ─────────────────────────────────────────────────── */

static int e2_read_block(uint32_t blk, void *buf) {
    uint32_t bs = g_e2.block_size;
    if (bs == 0 || bs > EXT2_MAX_BLOCK_SIZE) return -1;
    /* 按扇区为单位读: 1KB 块 = 2 扇区, 4KB 块 = 8 扇区 */
    return WJZKernel_blk_read((uint64_t)blk * (bs / 512), buf, bs / 512);
}

/* 读一段字节 (可以不对齐块边界), 按块切 */
static int e2_read_bytes(uint64_t off, void *dst, uint32_t len) {
    uint32_t bs = g_e2.block_size;
    uint8_t *d = dst;
    uint8_t tmp[EXT2_MAX_BLOCK_SIZE];

    while (len > 0) {
        uint32_t blk = (uint32_t)(off / bs);
        uint32_t in  = (uint32_t)(off % bs);
        uint32_t n   = bs - in;
        if (n > len) n = len;

        if (e2_read_block(blk, tmp) != 0) return -1;
        memcpy(d, tmp + in, n);

        d   += n;
        off += n;
        len -= n;
    }
    return 0;
}

static int e2_read_gd(uint32_t group, ext2_gd_t *gd) {
    uint64_t off = (uint64_t)g_e2.gd_block * g_e2.block_size +
                   (uint64_t)group * sizeof(ext2_gd_t);
    return e2_read_bytes(off, gd, sizeof(ext2_gd_t));
}

static int e2_read_inode(uint32_t ino, ext2_inode_t *inode) {
    if (ino == 0 || g_e2.inodes_per_group == 0) return -1;
    uint32_t group = (ino - 1) / g_e2.inodes_per_group;
    uint32_t index = (ino - 1) % g_e2.inodes_per_group;
    if (group >= g_e2.group_count) return -1;

    ext2_gd_t gd;
    if (e2_read_gd(group, &gd) != 0) return -1;

    uint64_t off = (uint64_t)gd.bg_inode_table * g_e2.block_size +
                   (uint64_t)index * g_e2.inode_size;
    memset(inode, 0, sizeof(*inode));
    return e2_read_bytes(off, inode, sizeof(*inode) > 128 ? 128 : sizeof(*inode));
}

/* 逻辑块号 → 物理块号 (0 = 空/洞) */
static uint32_t e2_bmap(const ext2_inode_t *inode, uint32_t lblk) {
    uint32_t bs = g_e2.block_size;
    uint32_t per = bs / 4;                    /* 一个间接块能装多少块号 */

    if (lblk < 12) return inode->i_block[lblk];

    lblk -= 12;
    if (lblk < per) {
        if (!inode->i_block[12]) return 0;
        uint32_t *t = (uint32_t *)g_blk;
        if (e2_read_block(inode->i_block[12], t) != 0) return 0;
        return t[lblk];
    }
    lblk -= per;

    if (lblk < per * per) {
        if (!inode->i_block[13]) return 0;
        uint32_t *t1 = (uint32_t *)g_blk;
        if (e2_read_block(inode->i_block[13], t1) != 0) return 0;
        uint32_t b2 = t1[lblk / per];
        if (b2 == 0) return 0;
        if (e2_read_block(b2, t1) != 0) return 0;
        return t1[lblk % per];
    }

    return 0;      /* 三级间接: 不支持 */
}

/* ── 路径解析 ─────────────────────────────────────────────────── */

/* 在目录 inode 里找 name。返回 inode 号, 0 = 没找到 */
static uint32_t e2_dir_lookup(const ext2_inode_t *dir, const char *name) {
    uint32_t bs = g_e2.block_size;
    uint32_t nblocks = (dir->i_size + bs - 1) / bs;
    size_t want = strlen(name);

    for (uint32_t b = 0; b < nblocks; b++) {
        uint32_t phys = e2_bmap(dir, b);
        if (!phys) continue;
        if (e2_read_block(phys, g_blk) != 0) return 0;

        uint32_t off = 0;
        while (off + 8 <= bs) {
            uint32_t ino    = *(uint32_t *)(g_blk + off);
            uint16_t rec    = *(uint16_t *)(g_blk + off + 4);
            uint8_t  nlen   = *(uint8_t  *)(g_blk + off + 6);
            if (rec < 8) break;                       /* 坏了, 别死循环 */
            if (ino != 0 && nlen == want &&
                memcmp(g_blk + off + 8, name, want) == 0)
                return ino;
            off += rec;
        }
    }
    return 0;
}

/* 主机路径(含挂载点前缀) → inode 号; 0 = 没找到 */
static uint32_t e2_resolve(const char *path, ext2_inode_t *out_inode) {
    if (!g_e2.ready || !path) return 0;

    const char *p = path;
    size_t plen = strlen(g_e2.prefix);
    if (plen && strncmp(p, g_e2.prefix, plen) == 0) p += plen;   /* 剥掉 /mnt */

    uint32_t ino = EXT2_ROOT_INO;
    if (e2_read_inode(ino, out_inode) != 0) return 0;

    char comp[256];
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;

        size_t n = 0;
        while (*p && *p != '/' && n < sizeof(comp) - 1) comp[n++] = *p++;
        comp[n] = '\0';

        if ((out_inode->i_mode & EXT2_S_IFMT) != EXT2_S_IFDIR) return 0;

        uint32_t child = e2_dir_lookup(out_inode, comp);
        if (child == 0) return 0;
        if (e2_read_inode(child, out_inode) != 0) return 0;
        ino = child;
    }
    return ino;
}

/* ── VFS 接口 ─────────────────────────────────────────────────── */

typedef struct {
    int           used;
    uint32_t      ino;
    ext2_inode_t  inode;
} e2_file_t;

#define E2_MAX_OPEN 16
static e2_file_t g_open[E2_MAX_OPEN];

static int ext2_open(const char *path, int flags, WJZKernel_mode_t mode, void **out) {
    (void)mode;

    /* 只读挂载: 带写/创建的打开一律拒绝, 别让调用方以为写成功了 */
    if (flags & (0x1 | 0x100 | 0x200)) return -1;

    ext2_inode_t inode;
    uint32_t ino = e2_resolve(path, &inode);
    if (ino == 0) return -1;

    for (int i = 0; i < E2_MAX_OPEN; i++) {
        if (!g_open[i].used) {
            g_open[i].used  = 1;
            g_open[i].ino   = ino;
            g_open[i].inode = inode;
            *out = &g_open[i];
            return 0;
        }
    }
    return -1;
}

static int ext2_close(void *file) {
    e2_file_t *f = file;
    if (f && f >= g_open && f < g_open + E2_MAX_OPEN) f->used = 0;
    return 0;
}

static WJZKernel_ssize_t ext2_read(void *file, void *buf, WJZKernel_size_t count,
                                   WJZKernel_off_t offset) {
    e2_file_t *f = file;
    if (!f || !f->used) return -1;
    if ((f->inode.i_mode & EXT2_S_IFMT) == EXT2_S_IFDIR) return -1;
    if (offset < 0 || (uint64_t)offset >= f->inode.i_size) return 0;

    uint64_t avail = (uint64_t)f->inode.i_size - (uint64_t)offset;
    if ((uint64_t)count > avail) count = (WJZKernel_size_t)avail;

    uint32_t bs = g_e2.block_size;
    uint8_t *d = buf;
    uint64_t off = (uint64_t)offset;
    uint64_t left = count;

    while (left > 0) {
        uint32_t lblk = (uint32_t)(off / bs);
        uint32_t in   = (uint32_t)(off % bs);
        uint32_t n    = bs - in;
        if ((uint64_t)n > left) n = (uint32_t)left;

        uint32_t phys = e2_bmap(&f->inode, lblk);
        if (!phys) {
            /* 洞: 按 0 填充 (ext2 稀疏文件就是这么读的) */
            memset(d, 0, n);
        } else {
            if (e2_read_block(phys, g_blk) != 0) return -1;
            memcpy(d, g_blk + in, n);
        }

        d    += n;
        off  += n;
        left -= n;
    }
    return (WJZKernel_ssize_t)count;
}

static WJZKernel_ssize_t ext2_write(void *file, const void *buf, WJZKernel_size_t count) {
    (void)file; (void)buf; (void)count;
    return -1;      /* 通过 WJZKernel_ext2_write_file() 整文件写; 追加写后面再说 */
}

WJZKernel_vfs_ops_t WJZKernel_ext2_ops = {
    .open  = ext2_open,
    .close = ext2_close,
    .read  = ext2_read,
    .write = ext2_write,
};

/* 目录列举: 跳过 "." 和 ".." */
int WJZKernel_ext2_listdir(const char *path, int index,
                           char *name_out, int name_len, int *is_dir) {
    if (!g_e2.ready || index < 0) return WJZKERNEL_ERR_INVAL;

    ext2_inode_t dir;
    if (e2_resolve(path, &dir) == 0) return WJZKERNEL_ERR_NOENT;
    if ((dir.i_mode & EXT2_S_IFMT) != EXT2_S_IFDIR) return WJZKERNEL_ERR_NOENT;

    uint32_t bs = g_e2.block_size;
    uint32_t nblocks = (dir.i_size + bs - 1) / bs;
    int seen = 0;

    for (uint32_t b = 0; b < nblocks; b++) {
        uint32_t phys = e2_bmap(&dir, b);
        if (!phys) continue;
        if (e2_read_block(phys, g_blk) != 0) return WJZKERNEL_ERR_IO;

        uint32_t off = 0;
        while (off + 8 <= bs) {
            uint32_t ino  = *(uint32_t *)(g_blk + off);
            uint16_t rec  = *(uint16_t *)(g_blk + off + 4);
            uint8_t  nlen = *(uint8_t  *)(g_blk + off + 6);
            if (rec < 8) break;

            if (ino != 0 && nlen > 0 && nlen < 256) {
                const char *nm = (const char *)(g_blk + off + 8);
                if (!(nlen == 1 && nm[0] == '.') &&
                    !(nlen == 2 && nm[0] == '.' && nm[1] == '.')) {
                    if (seen == index) {
                        if (name_out && name_len > 0) {
                            int n = nlen < name_len - 1 ? nlen : name_len - 1;
                            memcpy(name_out, nm, (size_t)n);
                            name_out[n] = '\0';
                        }
                        if (is_dir) {
                            ext2_inode_t ci;
                            *is_dir = (e2_read_inode(ino, &ci) == 0 &&
                                       (ci.i_mode & EXT2_S_IFMT) == EXT2_S_IFDIR);
                        }
                        return WJZKERNEL_OK;
                    }
                    seen++;
                }
            }
            off += rec;
        }
    }
    return WJZKERNEL_ERR_NOENT;      /* 越界 = 列举结束 */
}

int WJZKernel_ext2_isdir(const char *path) {
    ext2_inode_t inode;
    if (!g_e2.ready) return 0;
    if (e2_resolve(path, &inode) == 0) return 0;
    return (inode.i_mode & EXT2_S_IFMT) == EXT2_S_IFDIR ? 1 : 0;
}

int WJZKernel_ext2_ready(void) { return g_e2.ready; }

void WJZKernel_ext2_set_prefix(const char *mountpoint) {
    if (!mountpoint) return;
    strncpy(g_e2.prefix, mountpoint, sizeof(g_e2.prefix) - 1);
    g_e2.prefix[sizeof(g_e2.prefix) - 1] = '\0';
}

/* 探测磁盘上的 ext2 超级块; 成功返回 0 并把参数准备好 */
int WJZKernel_ext2_probe(void) {
    if (!WJZKernel_blk_present()) return -1;

    uint8_t sec[1024];
    /* 超级块固定在字节偏移 1024 = 扇区 2, 长度 1024 字节 */
    if (WJZKernel_blk_read(2, sec, 2) != 0) return -2;

    ext2_super_t *sb = (ext2_super_t *)sec;
    if (sb->s_magic != EXT2_MAGIC) return -3;
    if (sb->s_log_block_size > 2) return -4;         /* 只支持 1/2/4KB */

    memset(&g_e2, 0, sizeof(g_e2));
    g_e2.block_size        = 1024u << sb->s_log_block_size;
    g_e2.first_data_block  = sb->s_first_data_block;
    g_e2.blocks_per_group  = sb->s_blocks_per_group;
    g_e2.inodes_per_group  = sb->s_inodes_per_group;
    g_e2.inode_size        = (sb->s_rev_level >= 1 && sb->s_inode_size >= 128)
                             ? sb->s_inode_size : 128;
    g_e2.group_count       = (sb->s_blocks_count + sb->s_blocks_per_group - 1) /
                             sb->s_blocks_per_group;
    /* 块组描述符表紧跟在超级块所在块之后: 1KB 块时是块 2, 4KB 块时是块 1 */
    g_e2.gd_block = g_e2.first_data_block + 1;

    if (g_e2.blocks_per_group == 0 || g_e2.inodes_per_group == 0) return -5;
    if (g_e2.group_count == 0) return -6;

    ext2_inode_t root;
    if (e2_read_inode(EXT2_ROOT_INO, &root) != 0) return -7;
    if ((root.i_mode & EXT2_S_IFMT) != EXT2_S_IFDIR) return -8;

    g_e2.ready = 1;
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  写路径: 建文件 / 建目录 / 删文件
 *
 *  只做单块组 (group_count == 1) —— 测试盘就是单块组, 多块组直接拒绝,
 *  免得"看起来写成功了其实写到了一半"。
 *  没有日志: 断电时机不好会留下半成品文件, 这里不做 fsck。
 * ═══════════════════════════════════════════════════════════════ */

#define EXT2_S_IFREG 0x8000

static uint8_t g_blk2[EXT2_MAX_BLOCK_SIZE];

static int e2_write_block(uint32_t blk, const void *buf) {
    uint32_t bs = g_e2.block_size;
    if (!g_e2.ready || !bs || bs > EXT2_MAX_BLOCK_SIZE) return -1;
    return WJZKernel_blk_write((uint64_t)blk * (bs / 512), buf, bs / 512);
}

/* 任意偏移写: 不对齐块边界时先读整块再改 */
static int e2_write_bytes(uint64_t off, const void *src, uint32_t len) {
    uint32_t bs = g_e2.block_size;
    const uint8_t *s = src;
    if (!bs) return -1;

    while (len > 0) {
        uint32_t blk = (uint32_t)(off / bs);
        uint32_t in  = (uint32_t)(off % bs);
        uint32_t n   = bs - in;
        if (n > len) n = len;

        if (n != bs && e2_read_block(blk, g_blk2) != 0) return -1;
        memcpy(g_blk2 + in, s, n);
        if (e2_write_block(blk, g_blk2) != 0) return -1;

        s   += n;
        off += n;
        len -= n;
    }
    return 0;
}

static int e2_sb_get(ext2_super_t *sb) {
    memset(sb, 0, sizeof(*sb));
    return e2_read_bytes(EXT2_SUPER_OFFSET, sb, sizeof(*sb));
}

static int e2_sb_put(const ext2_super_t *sb) {
    return e2_write_bytes(EXT2_SUPER_OFFSET, sb, sizeof(*sb));
}

static int e2_gd_put(uint32_t group, const ext2_gd_t *gd) {
    uint64_t off = (uint64_t)g_e2.gd_block * g_e2.block_size +
                   (uint64_t)group * sizeof(ext2_gd_t);
    return e2_write_bytes(off, gd, sizeof(*gd));
}

static int e2_write_inode(uint32_t ino, const ext2_inode_t *inode) {
    if (ino == 0) return -1;
    uint32_t group = (ino - 1) / g_e2.inodes_per_group;
    uint32_t index = (ino - 1) % g_e2.inodes_per_group;
    if (group >= g_e2.group_count) return -1;

    ext2_gd_t gd;
    if (e2_read_gd(group, &gd) != 0) return -1;

    uint64_t off = (uint64_t)gd.bg_inode_table * g_e2.block_size +
                   (uint64_t)index * g_e2.inode_size;
    return e2_write_bytes(off, inode, sizeof(*inode) > 128 ? 128 : sizeof(*inode));
}

/* 位图里找一个 0 位, 置 1, 写回。成功返回 0 并给出位号 */
static int e2_bitmap_alloc(uint32_t bm_blk, uint32_t limit, uint32_t start,
                           uint32_t *bit_out) {
    if (e2_read_block(bm_blk, g_blk2) != 0) return -1;

    for (uint32_t i = start; i < limit; i++) {
        if (!(g_blk2[i >> 3] & (1u << (i & 7)))) {
            g_blk2[i >> 3] |= (uint8_t)(1u << (i & 7));
            if (e2_write_block(bm_blk, g_blk2) != 0) return -1;
            *bit_out = i;
            return 0;
        }
    }
    return -1;
}

static int e2_bitmap_free(uint32_t bm_blk, uint32_t bit) {
    if (e2_read_block(bm_blk, g_blk2) != 0) return -1;
    g_blk2[bit >> 3] &= (uint8_t)~(1u << (bit & 7));
    return e2_write_block(bm_blk, g_blk2);
}

static int e2_alloc_inode(uint32_t *ino_out) {
    if (g_e2.group_count != 1) return -1;

    ext2_gd_t gd;
    ext2_super_t sb;
    if (e2_read_gd(0, &gd) != 0 || e2_sb_get(&sb) != 0) return -1;

    uint32_t bit;
    if (e2_bitmap_alloc(gd.bg_inode_bitmap, g_e2.inodes_per_group, 0, &bit) != 0)
        return -1;

    if (gd.bg_free_inodes_count > 0) gd.bg_free_inodes_count--;
    if (sb.s_free_inodes_count > 0) sb.s_free_inodes_count--;
    if (e2_gd_put(0, &gd) != 0 || e2_sb_put(&sb) != 0) return -1;

    *ino_out = bit + 1;
    return 0;
}

/* 1KB 块时位图 bit0 = 块 1 (块 0 是 boot, 不在位图里) */
static int e2_alloc_block(uint32_t *blk_out) {
    if (g_e2.group_count != 1) return -1;

    ext2_gd_t gd;
    ext2_super_t sb;
    if (e2_read_gd(0, &gd) != 0 || e2_sb_get(&sb) != 0) return -1;

    uint32_t bit;
    if (e2_bitmap_alloc(gd.bg_block_bitmap, g_e2.blocks_per_group, 0, &bit) != 0)
        return -1;

    uint32_t blk = g_e2.first_data_block + bit;
    if (blk == 0 || blk >= sb.s_blocks_count) return -1;

    if (gd.bg_free_blocks_count > 0) gd.bg_free_blocks_count--;
    if (sb.s_free_blocks_count > 0) sb.s_free_blocks_count--;
    if (e2_gd_put(0, &gd) != 0 || e2_sb_put(&sb) != 0) return -1;

    /* 清零: 不把上一位主人的数据当成新文件内容 */
    memset(g_blk2, 0, g_e2.block_size);
    if (e2_write_block(blk, g_blk2) != 0) return -1;

    *blk_out = blk;
    return 0;
}

/* 往目录里加一条目录项; dir 是父目录 inode (可能被追加块, 所以要求回写) */
static int e2_dir_add(uint32_t dir_ino, ext2_inode_t *dir, const char *name,
                      uint32_t child_ino, uint8_t ftype) {
    uint32_t bs = g_e2.block_size;
    size_t nlen = strlen(name);
    if (nlen == 0 || nlen > 255) return -1;
    uint32_t need = (uint32_t)((8 + nlen + 3) & ~3u);

    uint32_t nblocks = (dir->i_size + bs - 1) / bs;

    for (uint32_t b = 0; b < nblocks; b++) {
        uint32_t phys = e2_bmap(dir, b);
        if (!phys) continue;
        if (e2_read_block(phys, g_blk) != 0) return -1;

        uint32_t off = 0;
        while (off + 8 <= bs) {
            uint32_t ino  = *(uint32_t *)(g_blk + off);
            uint16_t rec  = *(uint16_t *)(g_blk + off + 4);
            uint8_t  nl   = *(uint8_t  *)(g_blk + off + 6);
            if (rec < 8 || off + rec > bs) return -1;

            if (ino == 0 && rec >= need) {
                /* 整条空项: 直接占用 */
                memset(g_blk + off, 0, rec);
                *(uint32_t *)(g_blk + off)     = child_ino;
                *(uint16_t *)(g_blk + off + 4) = (uint16_t)rec;
                *(uint8_t  *)(g_blk + off + 6) = (uint8_t)nlen;
                *(uint8_t  *)(g_blk + off + 7) = ftype;
                memcpy(g_blk + off + 8, name, nlen);
                return e2_write_block(phys, g_blk);
            }

            uint32_t minrec = (uint32_t)((8 + nl + 3) & ~3u);
            if (ino != 0 && rec >= minrec + need) {
                /* 把上一条的 rec_len 收紧, 腾出尾部 */
                *(uint16_t *)(g_blk + off + 4) = (uint16_t)minrec;
                uint32_t noff = off + minrec;
                uint32_t nrec = rec - minrec;
                memset(g_blk + noff, 0, nrec);
                *(uint32_t *)(g_blk + noff)     = child_ino;
                *(uint16_t *)(g_blk + noff + 4) = (uint16_t)nrec;
                *(uint8_t  *)(g_blk + noff + 6) = (uint8_t)nlen;
                *(uint8_t  *)(g_blk + noff + 7) = ftype;
                memcpy(g_blk + noff + 8, name, nlen);
                return e2_write_block(phys, g_blk);
            }
            off += rec;
        }
    }

    /* 目录里没有空位了: 追加一个新块 (只支持直接块范围) */
    if (nblocks >= 12) return -1;

    uint32_t newblk;
    if (e2_alloc_block(&newblk) != 0) return -1;

    memset(g_blk, 0, bs);
    *(uint32_t *)(g_blk)     = child_ino;
    *(uint16_t *)(g_blk + 4) = (uint16_t)bs;
    *(uint8_t  *)(g_blk + 6) = (uint8_t)nlen;
    *(uint8_t  *)(g_blk + 7) = ftype;
    memcpy(g_blk + 8, name, nlen);
    if (e2_write_block(newblk, g_blk) != 0) return -1;

    dir->i_block[nblocks] = newblk;
    dir->i_size += bs;
    dir->i_blocks += bs / 512;
    return e2_write_inode(dir_ino, dir);
}

/* 把路径拆成 (父目录, 文件名) */
static int e2_split(const char *path, char *parent, size_t plen,
                    char *name, size_t nlen) {
    size_t n = strlen(path);
    while (n > 1 && path[n - 1] == '/') n--;

    size_t slash = n;
    while (slash > 0 && path[slash - 1] != '/') slash--;
    if (slash == 0) return -1;

    size_t nl = n - slash;
    if (nl == 0 || nl >= nlen) return -1;
    memcpy(name, path + slash, nl);
    name[nl] = '\0';

    size_t pl = slash;
    if (pl == 0) pl = 1;                     /* 根 */
    if (pl >= plen) return -1;
    memcpy(parent, path, pl);
    parent[pl] = '\0';
    return 0;
}

/* 建一个普通文件并写入 data (size 字节)。已存在返回 -1 */
int WJZKernel_ext2_create(const char *path, const void *data, uint32_t size,
                          uint16_t mode) {
    if (!g_e2.ready || !path || !data) return -1;
    if (g_e2.group_count != 1) return -1;

    char parent[256], name[128];
    if (e2_split(path, parent, sizeof(parent), name, sizeof(name)) != 0) return -1;

    ext2_inode_t dir;
    uint32_t dir_ino = e2_resolve(parent, &dir);
    if (dir_ino == 0) return -2;
    if ((dir.i_mode & EXT2_S_IFMT) != EXT2_S_IFDIR) return -2;
    if (e2_dir_lookup(&dir, name) != 0) return -3;     /* 已经有了 */

    uint32_t bs = g_e2.block_size;
    uint32_t nblocks = (size + bs - 1) / bs;
    uint32_t per = bs / 4;
    if (nblocks > 12 + per) return -4;                  /* 二级间接不做 */

    uint32_t ino;
    if (e2_alloc_inode(&ino) != 0) return -5;

    /* 先在目录里挂上 (失败时不会留下看不见的孤儿 inode) */
    if (mode == 0) mode = 0x81A4;
    if (e2_dir_add(dir_ino, &dir, name, ino, (uint8_t)((mode & EXT2_S_IFMT) == EXT2_S_IFDIR ? 2 : 1)) != 0)
        return -6;

    ext2_inode_t inode;
    memset(&inode, 0, sizeof(inode));
    inode.i_mode        = mode;
    inode.i_links_count = 1;
    inode.i_size        = size;

    uint32_t n = 0;
    for (uint32_t b = 0; b < nblocks && b < 12; b++, n++) {
        uint32_t blk;
        if (e2_alloc_block(&blk) != 0) return -7;
        inode.i_block[b] = blk;

        uint32_t off = b * bs;
        uint32_t chunk = size - off > bs ? bs : size - off;
        memset(g_blk, 0, bs);
        memcpy(g_blk, (const uint8_t *)data + off, chunk);
        if (e2_write_block(blk, g_blk) != 0) return -7;
    }

    if (nblocks > 12) {
        uint32_t ind;
        if (e2_alloc_block(&ind) != 0) return -7;
        inode.i_block[12] = ind;
        memset(g_blk, 0, bs);
        for (; n < nblocks; n++) {
            uint32_t blk;
            if (e2_alloc_block(&blk) != 0) return -7;
            *(uint32_t *)(g_blk + (n - 12) * 4) = blk;

            uint32_t off = n * bs;
            uint32_t chunk = size - off > bs ? bs : size - off;
            memset(g_blk2, 0, bs);
            memcpy(g_blk2, (const uint8_t *)data + off, chunk);
            if (e2_write_block(blk, g_blk2) != 0) return -7;
        }
        if (e2_write_block(ind, g_blk) != 0) return -7;
    }

    inode.i_blocks = (nblocks + (nblocks > 12 ? 1 : 0)) * (bs / 512);
    if (e2_write_inode(ino, &inode) != 0) return -8;

    return (int)ino;
}

/* 建目录 (含 "." 和 "..") */
int WJZKernel_ext2_mkdir(const char *path) {
    if (!g_e2.ready || !path) return -1;
    if (g_e2.group_count != 1) return -1;

    char parent[256], name[128];
    if (e2_split(path, parent, sizeof(parent), name, sizeof(name)) != 0) return -1;

    ext2_inode_t dir;
    uint32_t dir_ino = e2_resolve(parent, &dir);
    if (dir_ino == 0) return -2;
    if (e2_dir_lookup(&dir, name) != 0) return -3;         /* 已存在 */

    uint32_t bs = g_e2.block_size;
    uint32_t ino, blk;
    if (e2_alloc_inode(&ino) != 0) return -5;
    if (e2_alloc_block(&blk) != 0) return -5;
    if (e2_dir_add(dir_ino, &dir, name, ino, 2) != 0) return -6;

    /* 目录块: "." → 自己, ".." → 父目录 */
    memset(g_blk, 0, bs);
    *(uint32_t *)(g_blk + 0) = ino;
    *(uint16_t *)(g_blk + 4) = 12;
    *(uint8_t  *)(g_blk + 6) = 1;
    *(uint8_t  *)(g_blk + 7) = 2;
    g_blk[8] = '.';

    *(uint32_t *)(g_blk + 12) = dir_ino;
    *(uint16_t *)(g_blk + 16) = (uint16_t)(bs - 12);
    *(uint8_t  *)(g_blk + 18) = 2;
    *(uint8_t  *)(g_blk + 19) = 2;
    g_blk[20] = '.';
    g_blk[21] = '.';
    if (e2_write_block(blk, g_blk) != 0) return -7;

    ext2_inode_t inode;
    memset(&inode, 0, sizeof(inode));
    inode.i_mode        = 0x41ED;          /* 目录 0755 */
    inode.i_links_count = 2;
    inode.i_size        = bs;
    inode.i_blocks      = bs / 512;
    inode.i_block[0]    = blk;
    if (e2_write_inode(ino, &inode) != 0) return -8;

    /* 父目录的链接数 +1 (子目录的 ".." 指过来的) */
    dir.i_links_count++;
    e2_write_inode(dir_ino, &dir);
    return (int)ino;
}

/* 删文件 (目录不递归; 只删普通文件, 免得手抖删掉整棵树) */
int WJZKernel_ext2_unlink(const char *path) {
    if (!g_e2.ready || !path) return -1;
    if (g_e2.group_count != 1) return -1;

    char parent[256], name[128];
    if (e2_split(path, parent, sizeof(parent), name, sizeof(name)) != 0) return -1;

    ext2_inode_t dir;
    uint32_t dir_ino = e2_resolve(parent, &dir);
    if (dir_ino == 0) return -2;

    uint32_t bs = g_e2.block_size;
    uint32_t nblocks = (dir.i_size + bs - 1) / bs;

    ext2_gd_t gd;
    ext2_super_t sb;
    if (e2_read_gd(0, &gd) != 0 || e2_sb_get(&sb) != 0) return -1;

    for (uint32_t b = 0; b < nblocks; b++) {
        uint32_t phys = e2_bmap(&dir, b);
        if (!phys) continue;
        if (e2_read_block(phys, g_blk) != 0) return -1;

        uint32_t off = 0;
        while (off + 8 <= bs) {
            uint32_t ino = *(uint32_t *)(g_blk + off);
            uint16_t rec = *(uint16_t *)(g_blk + off + 4);
            uint8_t  nl  = *(uint8_t  *)(g_blk + off + 6);
            if (rec < 8 || off + rec > bs) return -1;

            if (ino != 0 && nl == strlen(name) &&
                memcmp(g_blk + off + 8, name, nl) == 0) {
                ext2_inode_t inode;
                if (e2_read_inode(ino, &inode) != 0) return -1;
                if ((inode.i_mode & EXT2_S_IFMT) == EXT2_S_IFDIR) return -3;

                /* 释放直接块 / 一级间接块 */
                uint32_t freed = 0;
                for (int i = 0; i < 12; i++) {
                    if (inode.i_block[i]) {
                        e2_bitmap_free(gd.bg_block_bitmap, inode.i_block[i] - g_e2.first_data_block);
                        freed++;
                    }
                }
                if (inode.i_block[12]) {
                    if (e2_read_block(inode.i_block[12], g_blk2) == 0) {
                        uint32_t per = bs / 4;
                        for (uint32_t k = 0; k < per; k++) {
                            uint32_t cb = *(uint32_t *)(g_blk2 + k * 4);
                            if (cb) {
                                e2_bitmap_free(gd.bg_block_bitmap, cb - g_e2.first_data_block);
                                freed++;
                            }
                        }
                    }
                    e2_bitmap_free(gd.bg_block_bitmap, inode.i_block[12] - g_e2.first_data_block);
                    freed++;
                }

                e2_bitmap_free(gd.bg_inode_bitmap, ino - 1);

                if (freed <= gd.bg_free_blocks_count) gd.bg_free_blocks_count -= (uint16_t)freed;
                if (freed <= sb.s_free_blocks_count) sb.s_free_blocks_count -= freed;
                sb.s_free_inodes_count++;
                gd.bg_free_inodes_count++;
                e2_gd_put(0, &gd);
                e2_sb_put(&sb);

                *(uint32_t *)(g_blk + off) = 0;      /* 目录项置空, rec_len 留着 */
                return e2_write_block(phys, g_blk);
            }
            off += rec;
        }
    }
    return -4;
}
