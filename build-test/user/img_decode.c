/*
 * img_decode.c —— WJZOS 无 libc 依赖的静态图像解码模块实现
 *
 * 仅使用栈/静态数组, 整数运算, 不引用 stdio/malloc/math/浮点。
 * 内存函数由 build-test/user/mini_libc.c 提供。
 *
 * 支持边界见 img_decode.h。
 */
#include "img_decode.h"
#include <stdint.h>
#include <stddef.h>

#ifdef WJZ_DEBUG
#include <stdio.h>
#define DBG(...) fprintf(stderr, __VA_ARGS__)
#else
#define DBG(...)
#endif

extern void *memcpy(void *d, const void *s, size_t n);
extern void *memset(void *d, int c, size_t n);
extern void *memmove(void *d, const void *s, size_t n);
extern int memcmp(const void *a, const void *b, size_t n);
extern size_t strlen(const char *s);

#define WJZ_PIXEL_CAP 4000000
#define PNG_ROW_MAX   32768
#define FRAG_MAX      32

/* ------------------------------------------------------------------ */
/* 小工具                                                              */
/* ------------------------------------------------------------------ */

static int be16(const unsigned char *p) { return (p[0] << 8) | p[1]; }
static int be32(const unsigned char *p) {
    return ((int)p[0] << 24) | ((int)p[1] << 16) | ((int)p[2] << 8) | p[3];
}

static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

static unsigned short pack565(int r, int g, int b) {
    r = clamp255(r); g = clamp255(g); b = clamp255(b);
    return (unsigned short)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* 计算等比输出尺寸: 一边顶到上限, 另一边按比例, 至少 1x1 */
static void out_dims(int W, int H, int max_w, int max_h, int *ow, int *oh) {
    int w, h;
    if (W * max_h > H * max_w) {
        w = max_w;
        h = H * max_w / W;
    } else {
        h = max_h;
        w = W * max_h / H;
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (w > max_w) w = max_w;
    if (h > max_h) h = max_h;
    *ow = w; *oh = h;
}

/* ================================================================== */
/* PNG: zlib/inflate + 行滤波 + 颜色转换                                */
/* ================================================================== */

/* ---- 规范 Huffman 表 ---- */
struct huf {
    int count[17];
    int off[17];
    int base[17];
    int sym[288];
    int maxlen;
};

static int huf_build(struct huf *h, const int *lens, int n) {
    int i, len, index = 0, code = 0;
    memset(h, 0, sizeof(*h));
    for (i = 0; i < n; i++) {
        if (lens[i] < 0 || lens[i] > 16) return 0;
        h->count[lens[i]]++;
    }
    for (len = 1; len <= 16; len++) {
        h->off[len] = index;
        for (i = 0; i < n; i++) if (lens[i] == len) h->sym[index++] = i;
    }
    for (len = 1; len <= 16; len++) {
        h->base[len] = code;
        code = (code + h->count[len]) << 1;
        if (h->count[len]) h->maxlen = len;
    }
    return h->maxlen > 0;
}

/* ---- deflate 位输入 ---- */
struct zsrc {
    const unsigned char *frag[FRAG_MAX];
    int flen[FRAG_MAX];
    int nf;
    int fi, fp;
};

struct zdec {
    struct zsrc src;
    int bitbuf;
    int bits;
    int eof;
    unsigned char win[32768];
    int wpos;
    /* 接收回调: 每解压出一个字节调用一次 */
    void (*emit)(void *ctx, unsigned char b);
    void *ctx;
};

static int zsrc_get(struct zsrc *z) {
    while (z->fi < z->nf) {
        if (z->fp < z->flen[z->fi]) return z->frag[z->fi][z->fp++];
        z->fi++; z->fp = 0;
    }
    return -1;
}

static int zbit(struct zdec *z) {
    if (!z->bits) {
        int b = zsrc_get(&z->src);
        if (b < 0) { z->eof = 1; return 0; }
        z->bitbuf = b; z->bits = 8;
    }
    z->bits--;
    int v = z->bitbuf & 1;
    z->bitbuf >>= 1;
    return v;
}

static int zbits(struct zdec *z, int n) {
    int v = 0, i;
    for (i = 0; i < n; i++) v |= zbit(z) << i;
    return v;
}

static void zemit(struct zdec *z, unsigned char b) {
    z->win[z->wpos] = b;
    z->wpos = (z->wpos + 1) & 32767;
    if (z->emit) z->emit(z->ctx, b);
}

static void zemit_match(struct zdec *z, int dist, int len) {
    int i, pos = (z->wpos - dist) & 32767;
    for (i = 0; i < len; i++) {
        zemit(z, z->win[pos]);
        pos = (pos + 1) & 32767;
    }
}

/* 符号 -> 长度/距离 附加位表 */
static const int len_base[29] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
};
static const int len_extra[29] = {
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
};
static const int dst_base[30] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
    1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
};
static const int dst_extra[30] = {
    0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
};

static int huf_decode(struct huf *h, struct zdec *z) {
    int code = 0, len;
    for (len = 1; len <= 16; len++) {
        code = (code << 1) | zbit(z);
        if (code >= h->base[len] && code < h->base[len] + h->count[len])
            return h->sym[h->off[len] + (code - h->base[len])];
    }
    return -1;
}

/* 固定 Huffman 长度表 */
static void fixed_lens(int *lit, int *dst) {
    int i;
    for (i = 0; i < 288; i++) lit[i] = 0;
    for (i = 0; i < 32; i++) dst[i] = 5;
    for (i = 0; i <= 143; i++) lit[i] = 8;
    for (i = 144; i <= 255; i++) lit[i] = 9;
    for (i = 256; i <= 279; i++) lit[i] = 7;
    for (i = 280; i <= 287; i++) lit[i] = 8;
}

static int inflate_block(struct zdec *z) {
    int bfinal = zbit(z);
    int btype = zbits(z, 2);
    int i;
    DBG("inflate block bfinal=%d btype=%d\n", bfinal, btype);

    if (btype == 0) {
        /* stored: 对齐到字节边界 */
        z->bits = 0;
        int LEN = zsrc_get(&z->src) | (zsrc_get(&z->src) << 8);
        int NLEN = zsrc_get(&z->src) | (zsrc_get(&z->src) << 8);
        if (LEN < 0 || NLEN < 0 || (NLEN ^ 0xFFFF) != LEN) return 0;
        for (i = 0; i < LEN; i++) {
            int b = zsrc_get(&z->src);
            if (b < 0) return 0;
            zemit(z, (unsigned char)b);
        }
        return bfinal ? 2 : 1;
    }

    struct huf hl, hd;
    int lit_lens[288], dst_lens[32];

    if (btype == 1) {
        fixed_lens(lit_lens, dst_lens);
        if (!huf_build(&hl, lit_lens, 288)) return 0;
        if (!huf_build(&hd, dst_lens, 32)) return 0;
    } else if (btype == 2) {
        /* 动态 Huffman */
        int hlit = zbits(z, 5) + 257;
        int hdist = zbits(z, 5) + 1;
        int hclen = zbits(z, 4) + 4;
        static const int cl_order[19] = {
            16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
        };
        int cl_lens[19], k;
        struct huf clh;
        for (k = 0; k < 19; k++) cl_lens[k] = 0;
        for (k = 0; k < hclen; k++) cl_lens[cl_order[k]] = zbits(z, 3);
        if (!huf_build(&clh, cl_lens, 19)) return 0;

        int all_lens[288 + 32];
        for (k = 0; k < hlit + hdist; k++) all_lens[k] = -1;
        int pos = 0;
        while (pos < hlit + hdist) {
            int s = huf_decode(&clh, z);
            if (s < 0) { DBG("clh decode fail hlit=%d hdist=%d hclen=%d\n", hlit, hdist, hclen); return 0; }
            if (s <= 15) { all_lens[pos++] = s; }
            else if (s == 16) {
                if (pos == 0) return 0;
                int rep = zbits(z, 2) + 3;
                for (k = 0; k < rep && pos < hlit + hdist; k++)
                    all_lens[pos] = all_lens[pos - 1], pos++;
            } else if (s == 17) {
                int rep = zbits(z, 3) + 3;
                for (k = 0; k < rep && pos < hlit + hdist; k++) all_lens[pos++] = 0;
            } else if (s == 18) {
                int rep = zbits(z, 7) + 11;
                for (k = 0; k < rep && pos < hlit + hdist; k++) all_lens[pos++] = 0;
            } else return 0;
        }
        for (k = 0; k < hlit; k++) lit_lens[k] = all_lens[k] < 0 ? 0 : all_lens[k];
        for (k = hlit; k < hlit + hdist; k++)
            dst_lens[k - hlit] = all_lens[k] < 0 ? 0 : all_lens[k];
        if (!huf_build(&hl, lit_lens, hlit)) return 0;
        if (!huf_build(&hd, dst_lens, hdist)) return 0;
    } else {
        return 0;
    }

    for (;;) {
        int s = huf_decode(&hl, z);
        if (s < 0) return 0;
        if (s == 256) return bfinal ? 2 : 1;
        if (s < 256) {
            zemit(z, (unsigned char)s);
        } else if (s >= 257 && s <= 285) {
            int li = s - 257;
            int len = len_base[li] + zbits(z, len_extra[li]);
            int ds = huf_decode(&hd, z);
            if (ds < 0 || ds > 29) return 0;
            int dist = dst_base[ds] + zbits(z, dst_extra[ds]);
            if (dist < 1 || dist > 32768) return 0;
            zemit_match(z, dist, len);
        } else {
            return 0;
        }
    }
}

/* ---- PNG 行重组状态 ---- */
struct png_ctx {
    int W, H, ctype, bpp, rowbytes;
    unsigned char pal[768];
    int pal_n;
    unsigned char prev[PNG_ROW_MAX];
    unsigned char cur[PNG_ROW_MAX];
    unsigned char raw[PNG_ROW_MAX];
    int state;       /* 0=待滤波字节, 1=待行数据 */
    int x;
    int y;
    int filter;
    /* 输出 */
    int ow, oh;
    unsigned short *out;
    int decode_ok;
};

static int paeth(int a, int b, int c) {
    int p = a + b - c;
    int pa = p - a, pb = p - b, pc = p - c;
    if (pa < 0) pa = -pa;
    if (pb < 0) pb = -pb;
    if (pc < 0) pc = -pc;
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

static void png_emit(void *ctx, unsigned char b) {
    struct png_ctx *p = (struct png_ctx *)ctx;
    if (p->y >= p->H || !p->decode_ok) return;

    if (p->state == 0) {
        p->filter = b;
        if (p->filter > 4) { p->decode_ok = 0; return; }
        p->state = 1; p->x = 0;
        return;
    }

    p->raw[p->x] = b;
    p->x++;
    if (p->x < p->rowbytes) return;

    /* 重建当前行 */
    int x;
    for (x = 0; x < p->rowbytes; x++) {
        int a = x >= p->bpp ? p->raw[x - p->bpp] : 0;
        int bb = p->prev[x];
        int c = x >= p->bpp ? p->prev[x - p->bpp] : 0;
        int v;
        switch (p->filter) {
            case 0: v = p->raw[x]; break;
            case 1: v = p->raw[x] + a; break;
            case 2: v = p->raw[x] + bb; break;
            case 3: v = p->raw[x] + ((a + bb) >> 1); break;
            default: v = p->raw[x] + paeth(a, bb, c); break;
        }
        p->cur[x] = (unsigned char)(v & 0xFF);
    }

    /* 颜色转换并写入输出画布 (最近邻; 输出像素区间覆盖, 支持放大/缩小) */
    {
        int pi = 0;
        int oy0 = p->y * p->oh / p->H;
        int oy1 = (p->y + 1) * p->oh / p->H;
        if (oy1 <= oy0) oy1 = oy0 + 1;
        if (oy1 > p->oh) oy1 = p->oh;
        if (oy0 > p->oh) oy0 = p->oh;
        for (x = 0; x < p->rowbytes; pi++) {
            int r, g, bl;
            switch (p->ctype) {
                case 0: r = g = bl = p->cur[x]; x++; break;
                case 2: r = p->cur[x]; g = p->cur[x+1]; bl = p->cur[x+2]; x += 3; break;
                case 3: {
                    int idx = p->cur[x]; x++;
                    if (idx >= p->pal_n) { r = g = bl = 0; }
                    else { r = p->pal[idx*3]; g = p->pal[idx*3+1]; bl = p->pal[idx*3+2]; }
                    break;
                }
                case 4: r = g = bl = p->cur[x]; x++; break;
                default: r = p->cur[x]; g = p->cur[x+1]; bl = p->cur[x+2]; x += p->bpp; break;
            }
            int ox0 = pi * p->ow / p->W;
            int ox1 = (pi + 1) * p->ow / p->W;
            if (ox1 <= ox0) continue;   /* 缩小丢点 */
            if (ox1 > p->ow) ox1 = p->ow;
            unsigned short pv = pack565(r, g, bl);
            int yy, xx;
            for (yy = oy0; yy < oy1; yy++) {
                unsigned short *row = p->out + yy * p->ow;
                for (xx = ox0; xx < ox1; xx++) row[xx] = pv;
            }
        }
    }

    memcpy(p->prev, p->cur, p->rowbytes);
    p->y++;
    p->state = 0;
}

static int png_decode(const unsigned char *data, int len,
                     int max_w, int max_h, unsigned short *out, int out_cap,
                     int *ow, int *oh) {
    static const unsigned char sig[8] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A
    };
    if (len < 8 || memcmp(data, sig, 8) != 0) return 0;

    struct png_ctx pc;
    memset(&pc, 0, sizeof(pc));
    pc.decode_ok = 1;

    const unsigned char *frag[FRAG_MAX];
    int flen[FRAG_MAX];
    int nf = 0;
    int W = 0, H = 0, bitdepth = 0, ctype = 0, interlace = -1;
    int have_ihdr = 0, have_iend = 0;

    int i = 8;
    while (i + 12 <= len) {
        int clen = be32(data + i);
        if (i + 12 + clen > len) return 0;
        const unsigned char *type = data + i + 4;
        const unsigned char *seg = data + i + 8;

        if (memcmp(type, "IHDR", 4) == 0) {
            if (clen < 13) return 0;
            W = be32(seg); H = be32(seg + 4);
            bitdepth = seg[8]; ctype = seg[9];
            /* seg[10] compression, seg[11] filter, seg[12] interlace */
            interlace = seg[12];
            if (W <= 0 || H <= 0) return 0;
            if ((long long)W * H > WJZ_PIXEL_CAP) return 0;
            if (bitdepth != 8) return 0;
            if (interlace != 0) return 0;
            if (ctype != 0 && ctype != 2 && ctype != 3 && ctype != 4 && ctype != 6) return 0;
            have_ihdr = 1;
        } else if (memcmp(type, "PLTE", 4) == 0) {
            pc.pal_n = clen / 3;
            if (pc.pal_n > 256) return 0;
            memcpy(pc.pal, seg, pc.pal_n * 3);
        } else if (memcmp(type, "IDAT", 4) == 0) {
            if (nf < FRAG_MAX) { frag[nf] = seg; flen[nf] = clen; nf++; }
            else return 0;
        } else if (memcmp(type, "IEND", 4) == 0) {
            have_iend = 1; break;
        }
        i += 12 + clen;
    }

    if (!have_ihdr || !have_iend || nf == 0) return 0;

    int bpp;
    if (ctype == 0 || ctype == 3) bpp = 1;
    else if (ctype == 4) bpp = 2;
    else if (ctype == 2) bpp = 3;
    else bpp = 4; /* ctype 6 RGBA */
    int rowbytes = W * bpp;
    if (rowbytes > PNG_ROW_MAX) return 0;

    pc.W = W; pc.H = H; pc.ctype = ctype; pc.bpp = bpp;
    pc.rowbytes = rowbytes;

    out_dims(W, H, max_w, max_h, &pc.ow, &pc.oh);
    if (pc.ow * pc.oh > out_cap) return 0;
    pc.out = out;
    *ow = pc.ow; *oh = pc.oh;

    /* zlib 头 */
    int p = 8;
    /* 重新定位第一个 IDAT 起始 */
    int zpos = 8;
    (void)zpos;
    if (nf == 0) return 0;
    int cmf = frag[0][0], flg = frag[0][1];
    DBG("zlib hdr cmf=0x%02x flg=0x%02x\n", cmf, flg);
    if ((cmf & 0x0F) != 8) { DBG("zlib CMF bad\n"); return 0; }
    if (((cmf << 8) + flg) % 31 != 0) { DBG("zlib FLG checksum bad\n"); return 0; }
    int skip = 2;
    if (flg & 0x20) skip += 4; /* FDICT: DICTID 跳过 */

    struct zdec z;
    memset(&z, 0, sizeof(z));
    int k;
    for (k = 0; k < nf; k++) {
        z.src.frag[k] = frag[k] + (k == 0 ? skip : 0);
        z.src.flen[k] = flen[k] - (k == 0 ? skip : 0);
        if (z.src.flen[k] < 0) return 0;
    }
    z.src.nf = nf;
    z.emit = png_emit;
    z.ctx = &pc;

    int block_status = 1;
    while (block_status == 1 && !z.eof) {
        block_status = inflate_block(&z);
        if (block_status < 0 || block_status == 0) return 0;
    }
    if (!pc.decode_ok || pc.y != H) return 0;
    return 1;
}

/* ================================================================== */
/* BMP                                                                 */
/* ================================================================== */

static int bmp_decode(const unsigned char *data, int len,
                     int max_w, int max_h, unsigned short *out, int out_cap,
                     int *ow, int *oh) {
    if (len < 26) return 0;
    if (data[0] != 'B' || data[1] != 'M') return 0;

    int data_off = data[10] | (data[11] << 8) | (data[12] << 16) | (data[13] << 24);
    int dib = data[14] | (data[15] << 8) | (data[16] << 16) | (data[17] << 24);
    if (dib != 40) return 0; /* 仅 BITMAPINFOHEADER */

    int W = data[18] | (data[19] << 8) | (data[20] << 16) | (data[21] << 24);
    int hh = data[22] | (data[23] << 8) | (data[24] << 16) | (data[25] << 24);
    int topdown = 0;
    if (hh < 0) { topdown = 1; hh = -hh; }
    int planes = data[26] | (data[27] << 8);
    int bpp = data[28] | (data[29] << 8);
    int comp = data[30] | (data[31] << 8) | (data[32] << 16) | (data[33] << 24);

    if (W <= 0 || hh <= 0 || planes != 1) return 0;
    if ((long long)W * hh > WJZ_PIXEL_CAP) return 0;
    if (comp != 0) return 0;
    if (bpp != 24 && bpp != 32) return 0;

    int bppb = bpp / 8;
    int row_pad = (4 - (W * bppb) % 4) % 4;

    out_dims(W, hh, max_w, max_h, ow, oh);
    if ((*ow) * (*oh) > out_cap) return 0;

    int y, x;
    for (y = 0; y < hh; y++) {
        int sy = topdown ? y : (hh - 1 - y);
        const unsigned char *row = data + data_off + sy * (W * bppb + row_pad);
        if (row + W * bppb > data + len) return 0;
        for (x = 0; x < W; x++) {
            const unsigned char *px = row + x * bppb;
            int b = px[0], g = px[1], r = px[2]; /* BGR */
            int ox = x * (*ow) / W;
            int oy = y * (*oh) / hh;
            out[oy * (*ow) + ox] = pack565(r, g, b);
        }
    }
    return 1;
}

/* ================================================================== */
/* JPEG baseline                                                       */
/* ================================================================== */

static const unsigned char zigzag[64] = {
    0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,
    12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,
    35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,
    58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63
};

/* IDCT 定点余弦表 Q14, ct[u][x] = C(u)cos((2x+1)u pi/16) */
static const int idct_ct[8][8] = {
    {11585,11585,11585,11585,11585,11585,11585,11585},
    {16069,13623,9102,3196,-3196,-9102,-13623,-16069},
    {15137,6270,-6270,-15137,-15137,-6270,6270,15137},
    {13623,-3196,-16069,-9102,9102,16069,3196,-13623},
    {11585,-11585,-11585,11585,11585,-11585,-11585,11585},
    {9102,-16069,3196,13623,-13623,-3196,16069,-9102},
    {6270,-15137,15137,-6270,-6270,15137,-15137,6270},
    {3196,-9102,13623,-16069,16069,-13623,9102,-3196}
};

struct jpg {
    const unsigned char *data;
    int len;
    int W, H, ns;
    int cid[4], cH[4], cV[4], cq[4];
    int qt[4][64];
    int qt_used[4];
    struct huf dc[4], ac[4];
    int dc_used[4], ac_used[4];
    int dri;
    int pred[4];
    /* 扫描 */
    int sns;
    int scomp[4], sdc[4], sac[4];
    /* 解码暂存: 每分量最多 4x4 块, 每块 64 */
    int blk[4][16][64];
    int ow, oh;
    unsigned short *out;
};

struct jbr {
    const unsigned char *d;
    int len;
    int pos;
    int bitbuf, bits;
    int marker, mcode;
};

static int jbr_bit(struct jbr *b) {
    if (b->marker) return 0;
    if (!b->bits) {
        if (b->pos >= b->len) { b->marker = 1; return 0; }
        int x = b->d[b->pos++];
        if (x == 0xFF) {
            if (b->pos < b->len && b->d[b->pos] == 0x00) {
                b->pos++; /* 填充字节 */
            } else {
                b->marker = 1;
                b->mcode = b->pos < b->len ? b->d[b->pos] : 0;
                b->pos--;
                DBG("JBR marker 0x%02x at pos=%d\n", b->mcode, b->pos);
                return 0;
            }
        }
        b->bitbuf = x; b->bits = 8;
    }
    b->bits--;
    return (b->bitbuf >> b->bits) & 1;
}

static int jbr_receive(struct jbr *b, int n) {
    int v = 0, i;
    for (i = 0; i < n; i++) v = (v << 1) | jbr_bit(b);
    if (n && v < (1 << (n - 1))) v -= (1 << n) - 1;   /* JPEG EXTEND: 负数 = v - 2^n + 1 */
    return v;
}

static int jhuf_decode(struct huf *h, struct jbr *b) {
    int code = 0, len;
    for (len = 1; len <= 16; len++) {
        code = (code << 1) | jbr_bit(b);
        if (code >= h->base[len] && code < h->base[len] + h->count[len])
            return h->sym[h->off[len] + (code - h->base[len])];
    }
    return -1;
}

static void jpg_idct(int *out, const int *coef) {
    /* 分离式 IDCT: 先行后列, 64 位累加避免溢出 */
    long long tmp[8][8];
    int x, y, u, v;
    for (v = 0; v < 8; v++) {
        for (x = 0; x < 8; x++) {
            long long a = 0;
            for (u = 0; u < 8; u++) a += (long long)coef[v * 8 + u] * idct_ct[u][x];
            tmp[v][x] = a;
        }
    }
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            long long a = 0;
            for (v = 0; v < 8; v++) a += tmp[v][x] * idct_ct[v][y];
            int val = (int)((a + (1LL << 29)) >> 30);
            out[y * 8 + x] = clamp255(val + 128);
        }
    }
}

static int jpg_decode_block(struct jpg *j, struct jbr *br, int comp, int blk_idx) {
    int coef[64];
    int k;
    for (k = 0; k < 64; k++) coef[k] = 0;

    int dct = j->sdc[comp];
    int act = j->sac[comp];
    if (dct > 3 || act > 3 || !j->dc_used[dct] || !j->ac_used[act]) {
        DBG("block %d table miss dc=%d(%d) ac=%d(%d)\n", comp, dct, j->dc_used[dct], act, j->ac_used[act]);
        return 0;
    }

    /* DC */
    int ds = jhuf_decode(&j->dc[dct], br);
    if (ds < 0) { DBG("DC huff fail comp=%d\n", comp); return 0; }
    int diff = jbr_receive(br, ds);
    j->pred[comp] += diff;
    coef[0] = j->pred[comp] * j->qt[j->cq[comp]][0];
    DBG("  blk comp=%d DC cat=%d diff=%d pred=%d\n", comp, ds, diff, j->pred[comp]);

    /* AC */
    int idx = 1;
    while (idx < 64) {
        int s = jhuf_decode(&j->ac[act], br);
        if (s < 0) return 0;
        if (s == 0) break; /* EOB */
        int run = s >> 4, size = s & 15;
        if (size == 0) {
            if (run == 15) { idx += 16; continue; }   /* ZRL: 跳过 16 个零 */
            return 0;                                  /* 非法符号 */
        }
        idx += run;
        if (idx >= 64) break;
        int amp = jbr_receive(br, size);
        coef[zigzag[idx]] = amp * j->qt[j->cq[comp]][idx];   /* qt 表按 zigzag 顺序存储 */
        DBG("    AC sym=0x%02x run=%d size=%d idx=%d\n", s, run, size, idx);
        idx++;
    }

    int pix[64];
    jpg_idct(pix, coef);
    memcpy(j->blk[comp][blk_idx], pix, sizeof(pix));
    return 1;
}

static int jpg_decode_scan(struct jpg *j, int start) {
    struct jbr br;
    memset(&br, 0, sizeof(br));
    br.d = j->data; br.len = j->len; br.pos = start;

    int Hmax = 1, Vmax = 1;
    int c;
    for (c = 0; c < j->sns; c++) {
        int k = j->scomp[c];
        if (j->cH[k] > Hmax) Hmax = j->cH[k];
        if (j->cV[k] > Vmax) Vmax = j->cV[k];
    }
    int mcu_w = Hmax * 8, mcu_h = Vmax * 8;
    int mcu_cols = (j->W + mcu_w - 1) / mcu_w;
    int mcu_rows = (j->H + mcu_h - 1) / mcu_h;

    int mcol, mrow;
    int rst_count = 0;

    DBG("SCAN mcu %dx%d start=%d\n", mcu_cols, mcu_rows, start);
    for (mrow = 0; mrow < mcu_rows; mrow++) {
        for (mcol = 0; mcol < mcu_cols; mcol++) {
            /* 解码本 MCU 各分量块 */
            for (c = 0; c < j->sns; c++) {
                int k = j->scomp[c];
                int bv, bh;
                for (bv = 0; bv < j->cV[k]; bv++) {
                    for (bh = 0; bh < j->cH[k]; bh++) {
                        int bi = bv * j->cH[k] + bh;
                        if (!jpg_decode_block(j, &br, c, bi)) return 0;
                    }
                }
            }

            DBG("MCU %d,%d pos=%d bits=%d\n", mrow, mcol, br.pos, br.bits);
            /* 渲染 MCU */
            int my, mx;
            for (my = 0; my < mcu_h; my++) {
                for (mx = 0; mx < mcu_w; mx++) {
                    int Y = 128, Cb = 128, Cr = 128;
                    for (c = 0; c < j->sns; c++) {
                        int k = j->scomp[c];
                        int cc = mx * j->cH[k] / Hmax;
                        int cr = my * j->cV[k] / Vmax;
                        int bh = cc >> 3, px = cc & 7;
                        int bv = cr >> 3, py = cr & 7;
                        int bi = bv * j->cH[k] + bh;
                        int v = j->blk[c][bi][py * 8 + px];
                        if (c == 0) Y = v;
                        else if (c == 1) Cb = v;
                        else Cr = v;
                    }
                    int x = mcol * mcu_w + mx;
                    int y = mrow * mcu_h + my;
                    if (x >= j->W || y >= j->H) continue;

                    int r, g, b;
                    if (j->ns == 1) {
                        r = g = b = Y;
                    } else {
                        int dcb = Cb - 128, dcr = Cr - 128;
                        r = Y + ((359 * dcr) >> 8);
                        g = Y - ((88 * dcb + 183 * dcr) >> 8);
                        b = Y + ((454 * dcb) >> 8);
                    }
                    int ox = x * j->ow / j->W;
                    int oy = y * j->oh / j->H;
                    if (ox < j->ow && oy < j->oh)
                        j->out[oy * j->ow + ox] = pack565(r, g, b);
                }
            }

            /* 重启标记处理 */
            if (br.marker) {
                if (br.mcode >= 0xD0 && br.mcode <= 0xD7) {
                    for (c = 0; c < 4; c++) j->pred[c] = 0;
                    br.pos += 2;
                    br.marker = 0; br.bitbuf = 0; br.bits = 0;
                    rst_count++;
                } else {
                    return 1; /* 扫描结束 */
                }
            } else if (j->dri > 0 && (++rst_count % j->dri) == 0) {
                /* 期望下一个标记为 RST; 由下一轮 bit 读取自然遇到 */
            }
        }
    }
    return 1;
}

static int jpeg_decode(const unsigned char *data, int len,
                       int max_w, int max_h, unsigned short *out, int out_cap,
                       int *ow, int *oh) {
    if (len < 4 || data[0] != 0xFF || data[1] != 0xD8) return 0;

    struct jpg j;
    memset(&j, 0, sizeof(j));
    j.data = data; j.len = len;

    int i = 2;
    int got_sof = 0;

    while (i + 2 <= len) {
        if (data[i] != 0xFF) return 0;
        int m = data[i + 1];
        if (m == 0xD8) { i += 2; continue; }
        if (m == 0xD9) break;
        if (m >= 0xD0 && m <= 0xD7) { i += 2; continue; }
        if (i + 4 > len) return 0;
        int slen = be16(data + i + 2);
        if (slen < 2 || i + 2 + slen > len) return 0;
        const unsigned char *seg = data + i + 4;
        int seg_len = slen - 2;
        DBG("marker 0x%02x slen=%d seg_len=%d\n", m, slen, seg_len);

        if (m == 0xC0) {
            /* baseline SOF0 */
            if (got_sof) return 0;
            if (seg_len < 8) return 0;
            int prec = seg[0];
            j.H = be16(seg + 1);
            j.W = be16(seg + 3);
            j.ns = seg[5];
            if (prec != 8) return 0;
            if (j.W <= 0 || j.H <= 0) return 0;
            if ((long long)j.W * j.H > WJZ_PIXEL_CAP) return 0;
            if (j.ns < 1 || j.ns > 4) return 0;
            if (seg_len < 6 + 3 * j.ns) return 0;
            int k;
            for (k = 0; k < j.ns; k++) {
                j.cid[k] = seg[6 + 3 * k];
                int hvs = seg[7 + 3 * k];
                j.cH[k] = hvs >> 4;
                j.cV[k] = hvs & 15;
                j.cq[k] = seg[8 + 3 * k];
                if (j.cH[k] < 1 || j.cH[k] > 4 || j.cV[k] < 1 || j.cV[k] > 4) return 0;
                if (j.cq[k] > 3) return 0;
            }
            got_sof = 1;
        } else if (m == 0xC2 || m == 0xC1 || m == 0xC3 || m == 0xC5 ||
                   m == 0xC6 || m == 0xC7 || m == 0xC9 || m == 0xCA ||
                   m == 0xCB || m == 0xCD || m == 0xCE || m == 0xCF) {
            return 0; /* 非 baseline */
        } else if (m == 0xDB) {
            int p = 0;
            while (p + 1 <= seg_len) {
                int pq_t = seg[p++];
                int pq = pq_t >> 4, tid = pq_t & 15;
                if (tid > 3) return 0;
                int n = pq == 0 ? 64 : 128;
                if (p + n > seg_len) return 0;
                if (pq == 0) {
                    int k;
                    for (k = 0; k < 64; k++) j.qt[tid][k] = seg[p + k];
                    j.qt_used[tid] = 1;
                }
                p += n;
            }
        } else if (m == 0xC4) {
            int p = 0;
            while (p + 1 <= seg_len) {
                int tc_th = seg[p++];
                int tc = tc_th >> 4, th = tc_th & 15;
                if (th > 3) return 0;
                int counts[17], total = 0, k;
                for (k = 1; k <= 16; k++) { counts[k] = seg[p++]; total += counts[k]; }
                if (p + total > seg_len || total > 256) return 0;
                /* 关键: JPEG 规范按 DHT 符号表的出现顺序分配规范码 (同码长内
                 * 不保证按符号值升序), 因此 lens 以"表内位置"为下标, 建表后
                 * 再把位置映射回真实符号值。 */
                int lens[256], raw[256];
                for (k = 0; k < 256; k++) { lens[k] = 0; raw[k] = 0; }
                int pos = 0;
                for (k = 1; k <= 16; k++) {
                    int r;
                    for (r = 0; r < counts[k]; r++) {
                        raw[pos] = seg[p++];
                        lens[pos] = k;
                        pos++;
                    }
                }
                DBG("DHT tc=%d th=%d total=%d\n", tc, th, total);
                if (total < 1) return 0;
                if (tc == 0) {
                    if (!huf_build(&j.dc[th], lens, total)) { DBG("DC build fail\n"); return 0; }
                    for (k = 0; k < total; k++) j.dc[th].sym[k] = raw[j.dc[th].sym[k]];
                    j.dc_used[th] = 1;
                } else {
                    if (!huf_build(&j.ac[th], lens, total)) { DBG("AC build fail\n"); return 0; }
                    for (k = 0; k < total; k++) j.ac[th].sym[k] = raw[j.ac[th].sym[k]];
                    j.ac_used[th] = 1;
                }
            }
        } else if (m == 0xDD) {
            if (seg_len < 2) return 0;
            j.dri = be16(seg);
        } else if (m == 0xDA) {
            if (!got_sof) return 0;
            if (seg_len < 1) return 0;
            j.sns = seg[0];
            if (j.sns < 1 || j.sns > 4) return 0;
            if (seg_len < 1 + 2 * j.sns + 3) return 0;
            int k;
            for (k = 0; k < j.sns; k++) {
                int cs = seg[1 + 2 * k];       /* 分量 id */
                int tdta = seg[2 + 2 * k];
                int ci = k, q;
                for (q = 0; q < j.ns; q++) if (j.cid[q] == cs) { ci = q; break; }
                j.scomp[k] = ci;
                j.sdc[k] = tdta >> 4;
                j.sac[k] = tdta & 15;
                if (j.sdc[k] > 3 || j.sac[k] > 3) return 0;
            }
            DBG("SOS ns=%d start=%d W=%d H=%d\n", j.sns, i + 2 + slen, j.W, j.H);
            out_dims(j.W, j.H, max_w, max_h, &j.ow, &j.oh);
            if (j.ow * j.oh > out_cap) return 0;
            j.out = out;
            *ow = j.ow; *oh = j.oh;
            int scan_start = i + 2 + slen;
            if (!jpg_decode_scan(&j, scan_start)) { DBG("scan failed\n"); return 0; }
            /* 扫描之后的标记由外层继续; 定位到当前位置 */
            return 1;
        }
        /* APPn / COM / 其它: 跳过 */
        i += 2 + slen;
    }

    return got_sof ? 1 : 0;
}

/* ================================================================== */
/* 探测                                                                 */
/* ================================================================== */

static int probe_png(const unsigned char *data, int len, int *w, int *h) {
    static const unsigned char sig[8] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A
    };
    if (len < 8 || memcmp(data, sig, 8) != 0) return 0;
    int i = 8;
    while (i + 12 <= len) {
        int clen = be32(data + i);
        if (i + 12 + clen > len) return 0;
        if (memcmp(data + i + 4, "IHDR", 4) == 0) {
            if (clen < 13) return 0;
            int W = be32(data + i + 8), H = be32(data + i + 12);
            if (W <= 0 || H <= 0) return 0;
            *w = W; *h = H;
            return 1;
        }
        i += 12 + clen;
    }
    return 0;
}

static int probe_jpeg(const unsigned char *data, int len, int *w, int *h) {
    if (len < 4 || data[0] != 0xFF || data[1] != 0xD8) return 0;
    int i = 2;
    while (i + 2 <= len) {
        if (data[i] != 0xFF) return 0;
        int m = data[i + 1];
        if (m == 0xD9) break;
        if (m >= 0xD0 && m <= 0xD7) { i += 2; continue; }
        if (i + 4 > len) return 0;
        int slen = be16(data + i + 2);
        if (slen < 2 || i + 2 + slen > len) return 0;
        const unsigned char *seg = data + i + 4;
        if (m == 0xC0) {
            if (slen < 9) return 0;
            *h = be16(seg + 1); *w = be16(seg + 3);
            return 1;
        }
        if (m == 0xC2) return 0; /* progressive 拒绝 */
        i += 2 + slen;
    }
    return 0;
}

static int probe_bmp(const unsigned char *data, int len, int *w, int *h) {
    if (len < 26) return 0;
    if (data[0] != 'B' || data[1] != 'M') return 0;
    int dib = data[14] | (data[15] << 8) | (data[16] << 16) | (data[17] << 24);
    if (dib != 40) return 0;
    int W = data[18] | (data[19] << 8) | (data[20] << 16) | (data[21] << 24);
    int hh = data[22] | (data[23] << 8) | (data[24] << 16) | (data[25] << 24);
    if (hh < 0) hh = -hh;
    if (W <= 0 || hh <= 0) return 0;
    *w = W; *h = hh;
    return 1;
}

int wjz_img_probe(const unsigned char *data, int len, int *w, int *h) {
    if (!data || len <= 0 || !w || !h) return 0;
    if (probe_png(data, len, w, h)) return 1;
    if (probe_jpeg(data, len, w, h)) return 2;
    if (probe_bmp(data, len, w, h)) return 3;
    return 0;
}

int wjz_img_decode_rgb565(const unsigned char *data, int len,
                          int max_w, int max_h,
                          unsigned short *out, int out_cap,
                          int *ow, int *oh) {
    if (!data || len <= 0 || !out || out_cap <= 0 || !ow || !oh) return 0;
    if (max_w < 1 || max_h < 1) return 0;
    *ow = 0; *oh = 0;

    int W, H;
    int fmt = wjz_img_probe(data, len, &W, &H);
    if (fmt == 1) return png_decode(data, len, max_w, max_h, out, out_cap, ow, oh);
    if (fmt == 2) return jpeg_decode(data, len, max_w, max_h, out, out_cap, ow, oh);
    if (fmt == 3) return bmp_decode(data, len, max_w, max_h, out, out_cap, ow, oh);
    return 0;
}
