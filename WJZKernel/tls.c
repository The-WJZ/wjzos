/*
 * tls.c — 最小 TLS 1.2 客户端 (ECDHE + AES-128-GCM + SHA-256)
 *
 * 只实现浏览器需要的一条路:
 *   ECDHE_RSA_WITH_AES_128_GCM_SHA256 (0xC02F)
 *   ECDHE_ECDSA_WITH_AES_128_GCM_SHA256 (0xC02B)
 *   密钥交换固定 x25519。
 *
 * 证书校验: tls_x509.c 内置 6 个根 CA，校验 X.509 DER 链、ECDSA/RSA 签名、
 * 有效期、CA 约束、SAN/CN 主机名；校验失败阻断握手并返回错误文本。
 * 明确不做的事:
 *   - 不支持 TLS 1.0/1.1/1.3、不支持会话复用/重协商/客户端证书
 *   - 加密套件只有 AES-128-GCM (SHA-256 PRF)
 */

#include "tls.h"
#include "net.h"
#include <stdint.h>
#include <string.h>
#include <stdio.h>

extern void serial_putc(char c);

static int s_dbg;
void WJZKernel_tls_set_debug(int on) { s_dbg = on; }

static void dbg(const char *s) {
    if (!s_dbg) return;
    while (*s) serial_putc(*s++);
}

static void dbg_hex(const uint8_t *p, int n) {
    if (!s_dbg) return;
    for (int i = 0; i < n; i++) {
        const char *h = "0123456789abcdef";
        serial_putc(h[p[i] >> 4]);
        serial_putc(h[p[i] & 15]);
    }
    serial_putc('\n');
}

/* ═══════════════════════════════════════════════════════════════
 *  SHA-256
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    uint32_t h[8];
    uint64_t len;
    uint8_t  buf[64];
    int      n;
} sha256_t;

static const uint32_t K256[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

#define ROR32(x,n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_block(sha256_t *c, const uint8_t *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR32(w[i - 15], 7) ^ ROR32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR32(w[i - 2], 17) ^ ROR32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3];
    uint32_t e = c->h[4], f = c->h[5], g = c->h[6], h = c->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = ROR32(e, 6) ^ ROR32(e, 11) ^ ROR32(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K256[i] + w[i];
        uint32_t S0 = ROR32(a, 2) ^ ROR32(a, 13) ^ ROR32(a, 22);
        uint32_t mj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
    c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static void sha256_init(sha256_t *c) {
    c->h[0] = 0x6a09e667; c->h[1] = 0xbb67ae85;
    c->h[2] = 0x3c6ef372; c->h[3] = 0xa54ff53a;
    c->h[4] = 0x510e527f; c->h[5] = 0x9b05688c;
    c->h[6] = 0x1f83d9ab; c->h[7] = 0x5be0cd19;
    c->len = 0;
    c->n = 0;
}

static void sha256_update(sha256_t *c, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    c->len += len;
    while (len > 0) {
        int take = 64 - c->n;
        if ((size_t)take > len) take = (int)len;
        memcpy(c->buf + c->n, p, (size_t)take);
        c->n += take;
        p += take;
        len -= (size_t)take;
        if (c->n == 64) { sha256_block(c, c->buf); c->n = 0; }
    }
}

static void sha256_final(sha256_t *c, uint8_t out[32]) {
    uint64_t bits = c->len * 8;
    uint8_t pad = 0x80;
    sha256_update(c, &pad, 1);
    uint8_t z = 0;
    while (c->n != 56) sha256_update(c, &z, 1);
    uint8_t lb[8];
    for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(bits >> (56 - i * 8));
    sha256_update(c, lb, 8);
    for (int i = 0; i < 8; i++) {
        out[i * 4]     = (uint8_t)(c->h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(c->h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(c->h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)c->h[i];
    }
}
static void sha256_buf(const void *d, size_t n, uint8_t out[32]) { sha256_t c; sha256_init(&c); sha256_update(&c, d, n); sha256_final(&c, out); }

/* ═══════════════════════════════════════════════════════════════
 *  HMAC-SHA256 / TLS PRF
 * ═══════════════════════════════════════════════════════════════ */

static void hmac_sha256(const uint8_t *key, int klen,
                        const void *msg, size_t mlen, uint8_t out[32]) {
    uint8_t k[64];
    uint8_t ipad[64], opad[64];
    memset(k, 0, sizeof(k));
    if (klen > 64) {
        sha256_t t; sha256_init(&t); sha256_update(&t, key, (size_t)klen);
        sha256_final(&t, k);
    } else {
        memcpy(k, key, (size_t)klen);
    }
    for (int i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(k[i] ^ 0x36);
        opad[i] = (uint8_t)(k[i] ^ 0x5c);
    }
    sha256_t c;
    sha256_init(&c);
    sha256_update(&c, ipad, 64);
    sha256_update(&c, msg, mlen);
    uint8_t ih[32];
    sha256_final(&c, ih);

    sha256_init(&c);
    sha256_update(&c, opad, 64);
    sha256_update(&c, ih, 32);
    sha256_final(&c, out);
}

/* P_SHA256(secret, label + seed) 输出 outlen 字节 */
static void tls_prf(const uint8_t *secret, int slen, const char *label,
                    const uint8_t *seed, int seedlen,
                    uint8_t *out, int outlen) {
    uint8_t ls[256];
    int llen = (int)strlen(label);
    memcpy(ls, label, (size_t)llen);
    if (seedlen > 0) memcpy(ls + llen, seed, (size_t)seedlen);
    int total = llen + seedlen;

    uint8_t a[32], tmp[32];
    hmac_sha256(secret, slen, ls, (size_t)total, a);

    uint8_t buf[300];
    int done = 0;
    while (done < outlen) {
        memcpy(buf, a, 32);
        memcpy(buf + 32, ls, (size_t)total);
        hmac_sha256(secret, slen, buf, (size_t)(32 + total), tmp);
        int take = outlen - done;
        if (take > 32) take = 32;
        memcpy(out + done, tmp, (size_t)take);
        done += take;
        hmac_sha256(secret, slen, a, 32, a);
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  AES-128 (只要加密方向, GCM 用)
 * ═══════════════════════════════════════════════════════════════ */

static const uint8_t AES_SBOX[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static uint8_t xtime(uint8_t x) {
    return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0));
}

static void aes128_expand(const uint8_t key[16], uint8_t rk[176]) {
    static const uint8_t RCON[10] = {0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36};
    memcpy(rk, key, 16);
    for (int i = 16; i < 176; i += 4) {
        uint8_t t[4];
        memcpy(t, rk + i - 4, 4);
        if (i % 16 == 0) {
            uint8_t tmp = t[0];
            t[0] = (uint8_t)(AES_SBOX[t[1]] ^ RCON[i / 16 - 1]);
            t[1] = AES_SBOX[t[2]];
            t[2] = AES_SBOX[t[3]];
            t[3] = AES_SBOX[tmp];
        }
        for (int j = 0; j < 4; j++) rk[i + j] = (uint8_t)(rk[i - 16 + j] ^ t[j]);
    }
}

static void aes128_encrypt(const uint8_t rk[176], const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16];
    memcpy(s, in, 16);
    for (int i = 0; i < 16; i++) s[i] ^= rk[i];

    for (int round = 1; round <= 10; round++) {
        uint8_t t[16];
        /* SubBytes + ShiftRows */
        t[0]  = AES_SBOX[s[0]];  t[1]  = AES_SBOX[s[5]];
        t[2]  = AES_SBOX[s[10]]; t[3]  = AES_SBOX[s[15]];
        t[4]  = AES_SBOX[s[4]];  t[5]  = AES_SBOX[s[9]];
        t[6]  = AES_SBOX[s[14]]; t[7]  = AES_SBOX[s[3]];
        t[8]  = AES_SBOX[s[8]];  t[9]  = AES_SBOX[s[13]];
        t[10] = AES_SBOX[s[2]];  t[11] = AES_SBOX[s[7]];
        t[12] = AES_SBOX[s[12]]; t[13] = AES_SBOX[s[1]];
        t[14] = AES_SBOX[s[6]];  t[15] = AES_SBOX[s[11]];
        if (round != 10) {
            for (int c = 0; c < 4; c++) {
                uint8_t *p = t + c * 4;
                uint8_t a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
                uint8_t all = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
                p[0] = (uint8_t)(a0 ^ all ^ xtime((uint8_t)(a0 ^ a1)));
                p[1] = (uint8_t)(a1 ^ all ^ xtime((uint8_t)(a1 ^ a2)));
                p[2] = (uint8_t)(a2 ^ all ^ xtime((uint8_t)(a2 ^ a3)));
                p[3] = (uint8_t)(a3 ^ all ^ xtime((uint8_t)(a3 ^ a0)));
            }
        }
        for (int i = 0; i < 16; i++) s[i] = (uint8_t)(t[i] ^ rk[round * 16 + i]);
    }
    memcpy(out, s, 16);
}

/* ═══════════════════════════════════════════════════════════════
 *  GHASH / AES-GCM
 * ═══════════════════════════════════════════════════════════════ */

static void gf128_mul(uint64_t z[2], const uint64_t x[2], const uint64_t y[2]) {
    uint64_t zh = 0, zl = 0;
    uint64_t vh = y[0], vl = y[1];
    for (int i = 0; i < 128; i++) {
        uint64_t bit = (i < 64) ? (x[0] >> (63 - i)) & 1 : (x[1] >> (127 - i)) & 1;
        if (bit) { zh ^= vh; zl ^= vl; }
        uint64_t lsb = vl & 1;
        vl = (vl >> 1) | (vh << 63);
        vh >>= 1;
        if (lsb) vh ^= 0xe100000000000000ULL;
    }
    z[0] = zh; z[1] = zl;
}

static void ghash_blocks(uint64_t acc[2], const uint64_t h[2],
                         const uint8_t *data, int len) {
    int i = 0;
    while (i + 16 <= len) {
        uint64_t x[2] = {0, 0};
        for (int k = 0; k < 8; k++) x[0] = (x[0] << 8) | data[i + k];
        for (int k = 8; k < 16; k++) x[1] = (x[1] << 8) | data[i + k];
        acc[0] ^= x[0]; acc[1] ^= x[1];
        gf128_mul(acc, acc, h);
        i += 16;
    }
    if (i < len) {
        uint8_t tmp[16];
        memset(tmp, 0, 16);
        memcpy(tmp, data + i, (size_t)(len - i));
        uint64_t x[2] = {0, 0};
        for (int k = 0; k < 8; k++) x[0] = (x[0] << 8) | tmp[k];
        for (int k = 8; k < 16; k++) x[1] = (x[1] << 8) | tmp[k];
        acc[0] ^= x[0]; acc[1] ^= x[1];
        gf128_mul(acc, acc, h);
    }
}

static void gcm_inc32(uint8_t ctr[16]) {
    for (int i = 15; i >= 12; i--) {
        if (++ctr[i] != 0) break;
    }
}

static void gcm_ctr(const uint8_t rk[176], const uint8_t j0[16],
                    const uint8_t *in, int len, uint8_t *out) {
    uint8_t ctr[16], stream[16];
    memcpy(ctr, j0, 16);
    int i = 0;
    while (i < len) {
        gcm_inc32(ctr);
        aes128_encrypt(rk, ctr, stream);
        int take = len - i;
        if (take > 16) take = 16;
        for (int k = 0; k < take; k++) out[i + k] = (uint8_t)(in[i + k] ^ stream[k]);
        i += take;
    }
}

/* 返回 0 = tag 正确 */
static int gcm_crypt(const uint8_t key[16], const uint8_t nonce[12],
                     const uint8_t *aad, int aadlen,
                     const uint8_t *in, int len, uint8_t *out,
                     const uint8_t *tag_in, uint8_t *tag_out) {
    uint8_t rk[176];
    aes128_expand(key, rk);

    uint8_t hb[16] = {0}, h[16];
    aes128_encrypt(rk, hb, h);

    uint8_t j0[16];
    memcpy(j0, nonce, 12);
    j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;

    if (len > 0) gcm_ctr(rk, j0, in, len, out);

    /* GCM 的 tag 永远对密文计算: 加密时 out 是密文, 解密时 in 是密文 */
    const uint8_t *ct = tag_in ? in : out;

    uint64_t acc[2] = {0, 0};
    uint64_t hh[2];
    hh[0] = 0; hh[1] = 0;
    for (int k = 0; k < 8; k++) hh[0] = (hh[0] << 8) | h[k];
    for (int k = 8; k < 16; k++) hh[1] = (hh[1] << 8) | h[k];

    if (aadlen > 0) ghash_blocks(acc, hh, aad, aadlen);
    if (len > 0) ghash_blocks(acc, hh, ct, len);

    uint8_t lens[16];
    uint64_t abits = (uint64_t)aadlen * 8, dbits = (uint64_t)len * 8;
    for (int k = 0; k < 8; k++) lens[k] = (uint8_t)(abits >> (56 - k * 8));
    for (int k = 0; k < 8; k++) lens[8 + k] = (uint8_t)(dbits >> (56 - k * 8));
    ghash_blocks(acc, hh, lens, 16);

    uint8_t s[16], ek[16];
    for (int k = 0; k < 8; k++) s[k] = (uint8_t)(acc[0] >> (56 - k * 8));
    for (int k = 0; k < 8; k++) s[8 + k] = (uint8_t)(acc[1] >> (56 - k * 8));
    aes128_encrypt(rk, j0, ek);
    for (int k = 0; k < 16; k++) s[k] ^= ek[k];

    if (tag_out) memcpy(tag_out, s, 16);
    if (tag_in) {
        uint8_t diff = 0;
        for (int k = 0; k < 16; k++) diff |= (uint8_t)(s[k] ^ tag_in[k]);
        return diff ? -1 : 0;
    }
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  X25519 (TweetNaCl 的 16x16-bit 域运算)
 * ═══════════════════════════════════════════════════════════════ */

typedef int64_t gf[16];

static const gf _121665 = {0xDB41,1};

static void car25519(gf o) {
    int64_t c;
    for (int i = 0; i < 16; i++) {
        o[i] += (1LL << 16);
        c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}

static void sel25519(gf p, gf q, int b) {
    int64_t t, c = ~(b - 1);
    for (int i = 0; i < 16; i++) {
        t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

static void pack25519(uint8_t *o, const gf n) {
    gf m, t;
    for (int i = 0; i < 16; i++) t[i] = n[i];
    car25519(t); car25519(t); car25519(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) {
        o[2 * i] = (uint8_t)(t[i] & 0xff);
        o[2 * i + 1] = (uint8_t)(t[i] >> 8);
    }
}

static void unpack25519(gf o, const uint8_t *n) {
    for (int i = 0; i < 16; i++)
        o[i] = (int64_t)n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}

static void gf_add(gf o, const gf a, const gf b) {
    for (int i = 0; i < 16; i++) o[i] = a[i] + b[i];
}

static void gf_sub(gf o, const gf a, const gf b) {
    for (int i = 0; i < 16; i++) o[i] = a[i] - b[i];
}

static void gf_mul(gf o, const gf a, const gf b) {
    int64_t t[31];
    for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++)
        for (int j = 0; j < 16; j++)
            t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    car25519(o);
    car25519(o);
}

static void gf_sqr(gf o, const gf a) { gf_mul(o, a, a); }

static void inv25519(gf o, const gf i) {
    gf c;
    for (int a = 0; a < 16; a++) c[a] = i[a];
    for (int a = 253; a >= 0; a--) {
        gf_sqr(c, c);
        if (a != 2 && a != 4) gf_mul(c, c, i);
    }
    for (int a = 0; a < 16; a++) o[a] = c[a];
}

static void x25519_scalarmult(uint8_t *q, const uint8_t *n, const uint8_t *p) {
    uint8_t z[32];
    gf x, a, b, c, d, e, f;
    for (int i = 0; i < 32; i++) z[i] = n[i];
    z[31] = (uint8_t)((z[31] & 127) | 64);
    z[0] &= 248;

    unpack25519(x, p);
    for (int i = 0; i < 16; i++) {
        b[i] = x[i];
        d[i] = a[i] = c[i] = 0;
    }
    a[0] = d[0] = 1;

    for (int i = 254; i >= 0; i--) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        sel25519(a, b, r);
        sel25519(c, d, r);
        gf_add(e, a, c);
        gf_sub(a, a, c);
        gf_add(c, b, d);
        gf_sub(b, b, d);
        gf_sqr(d, e);
        gf_sqr(f, a);
        gf_mul(a, c, a);
        gf_mul(c, b, e);
        gf_add(e, a, c);
        gf_sub(a, a, c);
        gf_sqr(b, a);
        gf_sub(c, d, f);
        gf_mul(a, c, _121665);
        gf_add(a, a, d);
        gf_mul(c, c, a);
        gf_mul(a, d, f);
        gf_mul(d, b, x);
        gf_sqr(b, e);
        sel25519(a, b, r);
        sel25519(c, d, r);
    }
    inv25519(c, c);
    gf_mul(a, a, c);
    pack25519(q, a);
}

/* ═══════════════════════════════════════════════════════════════
 *  随机数 (够用即可: rdtsc + 地址搅一搅)
 * ═══════════════════════════════════════════════════════════════ */

static uint64_t s_rand_state = 0x9e3779b97f4a7c15ULL;

static uint64_t rdtsc(void) {
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static void tls_random(uint8_t *out, int n) {
    if (s_rand_state == 0x9e3779b97f4a7c15ULL)
        s_rand_state ^= rdtsc() ^ (uint64_t)(uintptr_t)&s_rand_state;
    for (int i = 0; i < n; i++) {
        s_rand_state ^= s_rand_state << 13;
        s_rand_state ^= s_rand_state >> 7;
        s_rand_state ^= s_rand_state << 17;
        out[i] = (uint8_t)(s_rand_state >> 24);
    }
}

/* ═══════════════════════════════════════════════════════════════
 *  记录层 / 握手
 * ═══════════════════════════════════════════════════════════════ */

#define REC_MAX      18432
#define APP_MAX      REC_MAX
#define HS_MAX       (64 * 1024)

static uint8_t  t_app[APP_MAX];
static int      t_app_len, t_app_off;

static int      t_ready;
static int      t_ems;
static int      t_enc_out, t_enc_in;
static uint64_t t_seq_out, t_seq_in;
static uint8_t  t_ckey[16], t_skey[16];
static uint8_t  t_civ[12], t_siv[12];
static uint8_t  t_master[48];

/* TLS 1.3 state */
static int      t_tls13;
static int      t_alpn_h2, t_offer_h2 = 1;
static uint8_t  t_13_priv[32], t_13_pub[32];
static uint8_t  t_13_hs[32], t_13_c_hs[32], t_13_s_hs[32];
static uint8_t  t_13_master[32], t_13_c_ap[32], t_13_s_ap[32];
static uint8_t  t_13_cert[8192];
static int      t_13_cert_len;
static const char *t_rd_err = "读记录失败";
static uint8_t  t_client_random[32], t_server_random[32];

static sha256_t t_hs;
static uint8_t  t_hsbuf[HS_MAX];
static int      t_hslen;

static const char *HOST;

static int tcp_write_all(const uint8_t *p, int n, int timeout_ms) {
    int off = 0;
    while (off < n) {
        int r = WJZKernel_net_tcp_send(p + off, n - off, timeout_ms);
        if (r < 0) return -1;
        if (r == 0) return 0;        /* 内核 TCP 的约定: 0 = 全部发出 */
        off += r;
    }
    return 0;
}

static int tcp_read_full(uint8_t *p, int n, int timeout_ms) {
    int off = 0;
    while (off < n) {
        int r = WJZKernel_net_tcp_recv(p + off, n - off, timeout_ms);
        if (r > 0) { off += r; continue; }
        return (r == 0) ? -2 : -1;  /* -2 超时, -1 对端关闭/重置 */
    }
    return 0;
}

static void put16(uint8_t *p, int v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put24(uint8_t *p, int v) { p[0] = (uint8_t)(v >> 16); p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)v; }
static int  get16(const uint8_t *p) { return (p[0] << 8) | p[1]; }
static int  get24(const uint8_t *p) { return (p[0] << 16) | (p[1] << 8) | p[2]; }

/* 发送一条记录 (TLS 1.2 显式 nonce / TLS 1.3 AEAD + inner content type) */
static int send_record(int type, const uint8_t *data, int len) {
    if (t_tls13) {
        uint8_t inner[REC_MAX + 1];
        if (len < 0 || len + 1 > (int)sizeof(inner)) return -1;
        memcpy(inner, data, (size_t)len); inner[len] = (uint8_t)type;
        uint8_t rec[REC_MAX + 8 + 32];
        rec[0] = 23; rec[1] = 3; rec[2] = 3;
        int clen = len + 1 + 16;
        put16(rec + 3, clen);
        uint8_t nonce[12];
        memcpy(nonce, t_civ, 12);
        for (int i = 0; i < 8; i++) nonce[4 + i] ^= (uint8_t)(t_seq_out >> (56 - i * 8));
        uint8_t tag[16];
        if (gcm_crypt(t_ckey, nonce, rec, 5, inner, len + 1, rec + 5, NULL, tag) != 0) return -1;
        memcpy(rec + 5 + len + 1, tag, 16);
        t_seq_out++;
        return tcp_write_all(rec, 5 + clen, 5000);
    }
    uint8_t rec[REC_MAX + 8 + 32];
    int off = 0;
    rec[off++] = (uint8_t)type;
    put16(rec + off, (type == 22 && !t_enc_out) ? 0x0301 : 0x0303); off += 2;
    off += 2;
    if (t_enc_out) {
        for (int i = 0; i < 8; i++) rec[off + i] = (uint8_t)(t_seq_out >> (56 - i * 8));
        uint8_t nonce[12], aad[13], tag[16];
        memcpy(nonce, t_civ, 4);
        memcpy(nonce + 4, rec + off, 8);
        off += 8;
        for (int i = 0; i < 8; i++) aad[i] = (uint8_t)(t_seq_out >> (56 - i * 8));
        aad[8] = (uint8_t)type; aad[9] = 3; aad[10] = 3; put16(aad + 11, len);
        gcm_crypt(t_ckey, nonce, aad, 13, data, len, rec + off, NULL, tag);
        off += len; memcpy(rec + off, tag, 16); off += 16; t_seq_out++;
    } else {
        memcpy(rec + off, data, (size_t)len); off += len;
    }
    put16(rec + 3, off - 5);
    return tcp_write_all(rec, off, 5000);
}

static int read_record(int *type, uint8_t *out, int max) {
    uint8_t hdr[5];
    int rr = tcp_read_full(hdr, 5, 15000);
    if (rr != 0) { t_rd_err = (rr == -2) ? "读TLS记录头超时" : "服务器关闭或重置了TLS连接(读头)"; return -1; }
    int t = hdr[0];
    int len = get16(hdr + 3);
    if (len <= 0 || len > REC_MAX) { t_rd_err = "TLS记录长度非法"; return -1; }
    uint8_t buf[REC_MAX];
    rr = tcp_read_full(buf, len, 15000);
    if (rr != 0) { t_rd_err = (rr == -2) ? "读TLS记录体超时" : "服务器关闭或重置了TLS连接(读体)"; return -1; }

    if (t_tls13) {
        if (t_enc_in && t == 23) {
            if (len < 17) return -1;
            uint8_t nonce[12];
            memcpy(nonce, t_siv, 12);
            for (int i = 0; i < 8; i++) nonce[4 + i] ^= (uint8_t)(t_seq_in >> (56 - i * 8));
            uint8_t inner[REC_MAX];
            int plen = len - 16;
            if (gcm_crypt(t_skey, nonce, hdr, 5, buf, plen, inner, buf + plen, NULL) != 0) {
                dbg("[tls13] 记录解密/校验失败\n");
                t_rd_err = "TLS1.3 记录解密/校验失败";
                return -1;
            }
            int idx = plen - 1;
            while (idx >= 0 && inner[idx] == 0) idx--;
            if (idx < 0) return -1;
            int inner_type = inner[idx];
            if (idx > max) return -1;
            memcpy(out, inner, (size_t)idx);
            t_seq_in++;
            *type = inner_type;
            return idx;
        }
        /* 未加密阶段 (ServerHello / 兼容 CCS) 明文透传 */
        if (len > max) return -1;
        memcpy(out, buf, (size_t)len);
        *type = t;
        return len;
    }

    if (t_enc_in) {
        if (len < 8 + 16) return -1;
        uint8_t nonce[12];
        memcpy(nonce, t_siv, 4);
        memcpy(nonce + 4, buf, 8);
        uint8_t aad[13];
        for (int i = 0; i < 8; i++) aad[i] = (uint8_t)(t_seq_in >> (56 - i * 8));
        aad[8] = (uint8_t)t; aad[9] = hdr[1]; aad[10] = hdr[2];
        int plen = len - 8 - 16;
        put16(aad + 11, plen);
        if (plen > max) return -1;
        if (gcm_crypt(t_skey, nonce, aad, 13, buf + 8, plen, out, buf + 8 + plen, NULL) != 0) {
            dbg("[tls] 记录解密/校验失败\n");
            return -1;
        }
        t_seq_in++;
        *type = t;
        return plen;
    }
    if (len > max) return -1;
    memcpy(out, buf, (size_t)len);
    *type = t;
    return len;
}

/* 把握手消息追加进 transcript 并发送 */
static int send_handshake(int type, const uint8_t *body, int blen) {
    uint8_t msg[HS_MAX];
    if (blen + 4 > HS_MAX) return -1;
    msg[0] = (uint8_t)type;
    put24(msg + 1, blen);
    memcpy(msg + 4, body, (size_t)blen);
    sha256_update(&t_hs, msg, (size_t)(blen + 4));
    return send_record(22, msg, blen + 4);
}

static int build_client_hello(uint8_t *body, int max) {
    uint8_t *p = body;
    p[0] = 3; p[1] = 3; p += 2;
    memcpy(p, t_client_random, 32); p += 32;
    *p++ = 0;                                  /* session id (empty) */
    /* TLS 1.3 AES-128-GCM-SHA256 + TLS 1.2 ECDHE AES-128-GCM */
    put16(p, 6); p += 2;
    put16(p, 0x1301); p += 2;
    put16(p, 0xC02F); p += 2;
    put16(p, 0xC02B); p += 2;
    *p++ = 1; *p++ = 0;                        /* compression null */
    uint8_t *ext_len = p; p += 2;

    /* server_name */
    int hl = (int)strlen(HOST);
    put16(p, 0x0000); p += 2; put16(p, hl + 5); p += 2;
    put16(p, hl + 3); p += 2; *p++ = 0; put16(p, hl); p += 2;
    memcpy(p, HOST, (size_t)hl); p += hl;

    /* supported_groups: x25519 + secp256r1 */
    put16(p, 0x000A); p += 2; put16(p, 6); p += 2; put16(p, 4); p += 2;
    put16(p, 0x001D); p += 2; put16(p, 0x0017); p += 2;

    /* ec_point_formats */
    put16(p, 0x000B); p += 2; put16(p, 2); p += 2; *p++ = 1; *p++ = 0;

    /* signature_algorithms: RSA-PSS SHA256 first (TLS 1.3), then ECDSA P-256 / TLS1.2 PKCS1 */
    put16(p, 0x000D); p += 2;
    put16(p, 12); p += 2; put16(p, 10); p += 2;
    put16(p, 0x0804); p += 2;   /* rsa_pss_rsae_sha256 */
    put16(p, 0x0403); p += 2;   /* ecdsa_secp256r1_sha256 */
    put16(p, 0x0401); p += 2;   /* rsa_pkcs1_sha256 */
    put16(p, 0x0501); p += 2;   /* rsa_pkcs1_sha384 */
    put16(p, 0x0503); p += 2;   /* ecdsa_secp384r1_sha384 */

    /* supported_versions: TLS 1.3, TLS 1.2 */
    put16(p, 0x002B); p += 2; put16(p, 5); p += 2;
    *p++ = 4; put16(p, 0x0304); p += 2; put16(p, 0x0303); p += 2;

    /* key_share: x25519 */
    put16(p, 0x0033); p += 2; put16(p, 38); p += 2;
    put16(p, 36); p += 2; put16(p, 0x001D); p += 2; put16(p, 32); p += 2;
    memcpy(p, t_13_pub, 32); p += 32;

    /* extended_master_secret (TLS1.2) */
    put16(p, 0x0017); p += 2; put16(p, 0); p += 2;
    /* renegotiation_info */
    put16(p, 0xFF01); p += 2; put16(p, 1); p += 2; *p++ = 0;
    if (t_offer_h2) {
        /* ALPN: h2, http/1.1 */
        put16(p, 0x0010); p += 2; put16(p, 14); p += 2;
        put16(p, 12); p += 2;
        *p++ = 2; *p++ = 'h'; *p++ = '2';
        *p++ = 8; memcpy(p, "http/1.1", 8); p += 8;
    }

    put16(ext_len, (int)(p - ext_len - 2));
    int total = (int)(p - body);
    (void)max;
    return total;
}

/* ── TLS 1.3 HKDF helpers ── */
extern int WJZKernel_x509_verify13(const uint8_t *mb, int ml, const char *host, char *err, int errcap);
extern int WJZKernel_x509_cv_verify(const uint8_t *certmsg, int cml, int scheme,
                                    const uint8_t *sig, int siglen, const uint8_t hash[32],
                                    char *err, int errcap);
static void hkdf_extract(const uint8_t salt[32], const uint8_t *ikm, int ilen, uint8_t out[32]) {
    hmac_sha256(salt, 32, ikm, (size_t)ilen, out);
}
static void hkdf_expand(const uint8_t prk[32], const uint8_t *info, int ilen, uint8_t *out, int olen) {
    uint8_t t[64]; int tlen = 0, off = 0; uint8_t ctr = 1;
    while (off < olen) {
        uint8_t buf[160]; int n = 0;
        if (tlen > 0) { memcpy(buf, t, (size_t)tlen); n = tlen; }
        if (ilen > 120) ilen = 120;
        memcpy(buf + n, info, (size_t)ilen); n += ilen;
        buf[n++] = ctr++;
        hmac_sha256(prk, 32, buf, (size_t)n, t); tlen = 32;
        int take = olen - off; if (take > 32) take = 32;
        memcpy(out + off, t, (size_t)take); off += take;
    }
}
static void hkdf_expand_label(const uint8_t secret[32], const char *label,
                              const uint8_t *ctx, int clen, uint8_t *out, int olen) {
    uint8_t info[160]; int n = 0; int ll = (int)strlen(label);
    info[n++] = (uint8_t)(olen >> 8); info[n++] = (uint8_t)olen;
    int fl = 6 + ll; info[n++] = (uint8_t)fl;
    memcpy(info + n, "tls13 ", 6); n += 6;
    memcpy(info + n, label, (size_t)ll); n += ll;
    info[n++] = (uint8_t)clen;
    if (clen > 0) { memcpy(info + n, ctx, (size_t)clen); n += clen; }
    hkdf_expand(secret, info, n, out, olen);
}
static void tls13_derive(const uint8_t secret[32], const char *label, const uint8_t th[32], uint8_t out[32]) {
    hkdf_expand_label(secret, label, th, 32, out, 32);
}
static void tls13_traffic_keys(const uint8_t secret[32], uint8_t key[16], uint8_t iv[12]) {
    hkdf_expand_label(secret, "key", NULL, 0, key, 16);
    hkdf_expand_label(secret, "iv", NULL, 0, iv, 12);
}

extern int WJZKernel_x509_verify(const uint8_t *mb, int ml, const char *host, char *err, int errcap);
static char t_last_err[192];
static int  t_last_ver = 0x0303;
const char *WJZKernel_tls_last_error(void) { return t_last_err; }
static int tls_fail(const char *why) {
    { int i=0; if (why) while (why[i] && i<191) { t_last_err[i]=why[i]; i++; } t_last_err[i]=0; }
    dbg("[tls] ");
    dbg(why);
    dbg("\n");
    return -1;
}

int WJZKernel_tls_open(const char *host) {
    t_ready = 0;
    t_last_err[0] = 0;
    t_alpn_h2 = 0;
    t_enc_out = t_enc_in = 0; t_ems = 0; t_tls13 = 0;
    t_seq_out = t_seq_in = 0;
    t_app_len = t_app_off = 0;
    t_hslen = 0; t_13_cert_len = 0;
    memset(t_civ, 0, sizeof(t_civ)); memset(t_siv, 0, sizeof(t_siv));
    HOST = host;

    sha256_init(&t_hs);
    tls_random(t_client_random, 32);
    tls_random(t_13_priv, 32);
    {
        static const uint8_t base[32] = {9,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
        x25519_scalarmult(t_13_pub, t_13_priv, base);
    }

    uint8_t body[640];
    int blen = build_client_hello(body, (int)sizeof(body));
    dbg("[tls] ClientHello(TLS1.3+1.2) -> "); dbg(host); dbg("\n");
    if (send_handshake(1, body, blen) != 0) return tls_fail("发 ClientHello 失败");

    int sent_key = 0;
    int got_ccs = 0;
    uint8_t server_pub[64];
    int server_curve = 0;
    int have_pub = 0;
    int cipher_gcm = 0;

    for (;;) {
        int type;
        uint8_t payload[REC_MAX];
        int n = read_record(&type, payload, (int)sizeof(payload));
        if (n < 0) return tls_fail(t_rd_err);

        if (type == 21) {
            if (n >= 2) { dbg("[tls] 收到 alert "); dbg_hex(payload, 2); }
            { char am[48]; int ac = (n >= 2) ? payload[1] : -1; snprintf(am, sizeof(am), "服务器发来 alert %d", ac); return tls_fail(am); }
        }
        if (type == 20) {
            if (t_tls13) { dbg("[tls13] 忽略兼容 CCS\n"); continue; }
            got_ccs = 1; t_enc_in = 1; t_seq_in = 0; dbg("[tls] CCS\n"); continue;
        }
        if (type != 22) continue;

        if (t_hslen + n > HS_MAX) return tls_fail("握手缓冲溢出");
        memcpy(t_hsbuf + t_hslen, payload, (size_t)n);
        t_hslen += n;

        int off = 0;
        while (off + 4 <= t_hslen) {
            int mt = t_hsbuf[off];
            int ml = get24(t_hsbuf + off + 1);
            if (off + 4 + ml > t_hslen) break;
            const uint8_t *mb = t_hsbuf + off + 4;

            if (mt == 2) {                       /* ServerHello */
                if (ml < 38) return tls_fail("ServerHello 太短");
                int ver = get16(mb);
                memcpy(t_server_random, mb + 2, 32);
                int sid = mb[34];
                int p = 35 + sid;
                if (p + 2 > ml) return tls_fail("ServerHello 解析失败");
                int cipher = get16(mb + p);
                int q = p + 3;
                int is13 = 0; const uint8_t *ks = NULL; int ksl = 0;
                if (q + 2 <= ml) {
                    int el = get16(mb + q); q += 2;
                    if (q + el > ml) el = ml - q;
                    int end = q + el;
                    while (q + 4 <= end) {
                        int et = get16(mb + q), eL = get16(mb + q + 2);
                        if (q + 4 + eL > end) break;
                        if (et == 0x002B && eL >= 2 && get16(mb + q + 4) == 0x0304) is13 = 1;
                        else if (et == 0x0017) t_ems = 1;
                        else if (et == 0x0033) { ks = mb + q + 4; ksl = eL; }
                        else if (et == 0x0010 && eL >= 3) {
                            const uint8_t *ap = mb + q + 4;
                            if ((eL >= 5 && ap[0] == 0 && ap[1] == 3 && ap[2] == 2 && ap[3] == 'h' && ap[4] == '2') || (ap[0] == 2 && ap[1] == 'h' && ap[2] == '2')) t_alpn_h2 = 1;
                        }
                        q += 4 + eL;
                    }
                }
                sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml));
                if (is13) {
                    if (cipher != 0x1301) return tls_fail("TLS1.3 服务器选了不支持的套件");
                    if (ver != 0x0303) return tls_fail("TLS1.3 ServerHello legacy version 错误");
                    if (!ks || ksl < 4) return tls_fail("TLS1.3 缺少 key_share");
                    if (get16(ks) != 0x001D || get16(ks + 2) != 32) return tls_fail("TLS1.3 key_share 不是 x25519");
                    uint8_t shared[32];
                    x25519_scalarmult(shared, t_13_priv, ks + 4);
                    uint8_t zeros[32]; memset(zeros, 0, 32);
                    uint8_t empty_h[32]; sha256_buf("", 0, empty_h);
                    uint8_t early[32], derived[32];
                    hkdf_extract(zeros, zeros, 32, early);
                    hkdf_expand_label(early, "derived", empty_h, 32, derived, 32);
                    hkdf_extract(derived, shared, 32, t_13_hs);
                    uint8_t th[32]; sha256_t tmp = t_hs; sha256_final(&tmp, th);
                    tls13_derive(t_13_hs, "c hs traffic", th, t_13_c_hs);
                    tls13_derive(t_13_hs, "s hs traffic", th, t_13_s_hs);
                    tls13_traffic_keys(t_13_s_hs, t_skey, t_siv);
                    tls13_traffic_keys(t_13_c_hs, t_ckey, t_civ);
                    t_tls13 = 1; t_enc_in = 1; t_seq_in = 0; t_seq_out = 0;
                    dbg("[tls13] ServerHello OK, handshake keys derived\n");
                } else {
                    if (cipher == 0xC02F || cipher == 0xC02B) cipher_gcm = 1;
                    else if (cipher == 0x009C) cipher_gcm = 2;
                    else return tls_fail("服务器选了不支持的密码套件");
                    if (ver != 0x0303) return tls_fail("不是 TLS 1.2");
                }
            } else if (mt == 11) {               /* Certificate */
                if (t_tls13) {
                    char cerr[128]; cerr[0] = 0;
                    if (WJZKernel_x509_verify13(mb, ml, HOST, cerr, (int)sizeof(cerr)) != 0) {
                        char msg[176]; int i = 0; const char *pre = "证书校验失败: ";
                        while (*pre && i < 175) msg[i++] = *pre++;
                        int j = 0; while (cerr[j] && i < 175) msg[i++] = cerr[j++]; msg[i] = 0;
                        dbg("[tls13] cert verify failed: "); dbg(cerr); dbg("\n");
                        return tls_fail(msg);
                    }
                    if (ml > (int)sizeof(t_13_cert)) return tls_fail("TLS1.3 证书消息过大");
                    memcpy(t_13_cert, mb, (size_t)ml); t_13_cert_len = ml;
                    dbg("[tls13] 证书链校验通过\n");
                    sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml));
                } else {
                    char cerr[128]; cerr[0] = 0;
                    if (WJZKernel_x509_verify(mb, ml, HOST, cerr, (int)sizeof(cerr)) != 0) {
                        char msg[176]; int i=0; const char *pre = "证书校验失败: ";
                        while (*pre && i<175) msg[i++]=*pre++;
                        int j=0; while (cerr[j] && i<175) msg[i++]=cerr[j++];
                        msg[i]=0; dbg("[tls] cert verify failed: "); dbg(cerr); dbg("\n");
                        return tls_fail(msg);
                    }
                    dbg("[tls] 证书链校验通过\n");
                    sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml));
                }
            } else if (mt == 15 && t_tls13) {     /* CertificateVerify */
                if (ml < 4) return tls_fail("CertificateVerify 太短");
                int scheme = get16(mb); int siglen = get16(mb + 2);
                if (4 + siglen > ml) return tls_fail("CertificateVerify 长度错误");
                uint8_t th[32]; sha256_t tmp = t_hs; sha256_final(&tmp, th);
                uint8_t content[64 + 33 + 1 + 32]; int cn = 0;
                memset(content, 0x20, 64); cn = 64;
                const char *lbl = "TLS 1.3, server CertificateVerify";
                memcpy(content + cn, lbl, 33); cn += 33;
                content[cn++] = 0;
                memcpy(content + cn, th, 32); cn += 32;
                uint8_t cvh[32]; sha256_buf(content, (size_t)cn, cvh);
                char cerr[128]; cerr[0] = 0;
                if (WJZKernel_x509_cv_verify(t_13_cert, t_13_cert_len, scheme, mb + 4, siglen, cvh, cerr, (int)sizeof(cerr)) != 0) {
                    char msg[176]; int i=0; const char *pre = "证书校验失败: ";
                    while (*pre && i<175) msg[i++]=*pre++;
                    int j=0; while (cerr[j] && i<175) msg[i++]=cerr[j++]; msg[i]=0;
                    return tls_fail(msg);
                }
                dbg("[tls13] CertificateVerify 验签通过\n");
                sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml));
            } else if (mt == 20 && t_tls13) {     /* server Finished / client? */
                if (t_ready) { sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml)); }
                else {
                    if (ml < 32) return tls_fail("TLS1.3 Finished 太短");
                    uint8_t th[32]; sha256_t tmp = t_hs; sha256_final(&tmp, th);
                    uint8_t fk[32], expect[32];
                    hkdf_expand_label(t_13_s_hs, "finished", NULL, 0, fk, 32);
                    hmac_sha256(fk, 32, th, 32, expect);
                    uint8_t diff = 0; for (int i=0;i<32;i++) diff |= (uint8_t)(mb[i]^expect[i]);
                    if (diff) return tls_fail("TLS1.3 服务器 Finished 校验失败");
                    sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml));
                    uint8_t th2[32]; tmp = t_hs; sha256_final(&tmp, th2);
                    uint8_t zeros[32]; memset(zeros, 0, 32);
                    uint8_t empty_h[32]; sha256_buf("", 0, empty_h);
                    uint8_t derived[32];
                    hkdf_expand_label(t_13_hs, "derived", empty_h, 32, derived, 32);
                    hkdf_extract(derived, zeros, 32, t_13_master);
                    tls13_derive(t_13_master, "c ap traffic", th2, t_13_c_ap);
                    tls13_derive(t_13_master, "s ap traffic", th2, t_13_s_ap);
                    uint8_t cfk[32], cver[32];
                    hkdf_expand_label(t_13_c_hs, "finished", NULL, 0, cfk, 32);
                    hmac_sha256(cfk, 32, th2, 32, cver);
                    if (send_handshake(20, cver, 32) != 0) return tls_fail("发 TLS1.3 Finished 失败");
                    tls13_traffic_keys(t_13_c_ap, t_ckey, t_civ);
                    tls13_traffic_keys(t_13_s_ap, t_skey, t_siv);
                    t_seq_out = 0; t_seq_in = 0;
                    t_ready = 1; t_last_ver = 0x0304; dbg("[tls13] 握手完成 (AES-128-GCM / X25519)\n");
                    return 0;
                }
            } else if (mt == 12) {               /* ServerKeyExchange (TLS1.2) */
                if (t_tls13) { sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml)); }
                else {
                    if (ml < 4) return tls_fail("密钥交换消息太短");
                    int ct = mb[0]; int curve = get16(mb + 1); int klen = mb[3];
                    if (ct != 3) return tls_fail("服务器密钥交换类型不是 named_curve");
                    if (curve == 0x001D) {
                        if (klen != 32 || ml < 4 + 32) return tls_fail("x25519 公钥长度不对");
                        memcpy(server_pub, mb + 4, 32); server_curve = curve; have_pub = 1;
                        if (s_dbg) { dbg("[tls] SKE x25519 pub="); dbg_hex(server_pub, 32); }
                    } else if (curve == 0x0017) {
                        if (klen != 65 || ml < 4 + 65 || mb[4] != 0x04) return tls_fail("secp256r1 公钥长度不对");
                        memcpy(server_pub, mb + 5, 64); server_curve = curve; have_pub = 1;
                        dbg("[tls] SKE secp256r1 pub 已接收\n");
                    } else return tls_fail("服务器选了不支持的椭圆曲线");
                    sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml));
                }
            } else if (mt == 14 && !t_tls13) {    /* ServerHelloDone */
                sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml));
                if (!have_pub) return tls_fail("没拿到服务器公钥");
                uint8_t priv[32], pub[65], pre[32];
                uint8_t cke[70]; int cke_len = 0;
                if (server_curve == 0x0017) {
                    extern int WJZKernel_p256_pubkey(const uint8_t *priv, uint8_t *pub64);
                    extern int WJZKernel_p256_ecdh(const uint8_t *priv, const uint8_t *peer64, uint8_t *out32);
                    int kg = -1;
                    for (int tries = 0; tries < 8 && kg != 0; tries++) {
                        tls_random(priv, 32);
                        kg = WJZKernel_p256_pubkey(priv, pub + 1);
                    }
                    if (kg != 0) return tls_fail("生成 P-256 客户端密钥失败");
                    pub[0] = 0x04;
                    if (WJZKernel_p256_ecdh(priv, server_pub, pre) != 0) return tls_fail("P-256 ECDH 计算失败");
                    cke[0] = 65; memcpy(cke + 1, pub, 65); cke_len = 66;
                } else {
                    x25519_scalarmult(pub, priv, (const uint8_t[]){
                        9,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0});
                    x25519_scalarmult(pre, priv, server_pub);
                    cke[0] = 32; memcpy(cke + 1, pub, 32); cke_len = 33;
                }
                if (send_handshake(16, cke, cke_len) != 0) return tls_fail("发 CKE 失败");
                uint8_t seed[64];
                if (t_ems) {
                    sha256_t tmp = t_hs; sha256_final(&tmp, seed);
                    tls_prf(pre, 32, "extended master secret", seed, 32, t_master, 48);
                } else {
                    memcpy(seed, t_client_random, 32); memcpy(seed + 32, t_server_random, 32);
                    tls_prf(pre, 32, "master secret", seed, 64, t_master, 48);
                }
                memcpy(seed, t_server_random, 32); memcpy(seed + 32, t_client_random, 32);
                uint8_t kb[40]; tls_prf(t_master, 48, "key expansion", seed, 64, kb, 40);
                memcpy(t_ckey, kb, 16); memcpy(t_skey, kb + 16, 16);
                memcpy(t_civ, kb + 32, 4); memcpy(t_siv, kb + 36, 4);
                uint8_t ccs = 1; if (send_record(20, &ccs, 1) != 0) return tls_fail("发 CCS 失败");
                t_enc_out = 1; t_seq_out = 0;
                uint8_t th[32], verify[12], fin[12];
                sha256_t tmp = t_hs; sha256_final(&tmp, th);
                tls_prf(t_master, 48, "client finished", th, 32, verify, 12);
                memcpy(fin, verify, 12);
                if (send_handshake(20, fin, 12) != 0) return tls_fail("发 Finished 失败");
                sent_key = 1; dbg("[tls] 已发 CKE/CCS/Finished\n");
            } else if (mt == 20 && !t_tls13 && sent_key) {
                uint8_t th[32], verify[12]; sha256_t tmp = t_hs; sha256_final(&tmp, th);
                tls_prf(t_master, 48, "server finished", th, 32, verify, 12);
                if (ml < 12) return tls_fail("Finished 太短");
                uint8_t diff = 0; for (int i=0;i<12;i++) diff |= (uint8_t)(mb[i]^verify[i]);
                if (diff) { dbg("[tls] 服务器 Finished 校验失败\n"); return tls_fail("Finished 不对"); }
                (void)got_ccs; (void)cipher_gcm; t_ready = 1; t_last_ver = 0x0303; dbg("[tls] TLS1.2 握手完成\n"); return 0;
            } else if (mt == 8 && t_tls13) {      /* EncryptedExtensions */
                /* TLS1.3 的 ALPN 在加密的 EE 扩展里，不在明文 ServerHello */
                if (ml >= 6) {
                    int eLen = (mb[0] << 8) | mb[1];
                    int ep = 2, eEnd = 2 + eLen;
                    if (eEnd > ml) eEnd = ml;
                    while (ep + 4 <= eEnd) {
                        int et = (mb[ep] << 8) | mb[ep + 1];
                        int el = (mb[ep + 2] << 8) | mb[ep + 3];
                        ep += 4;
                        if (ep + el > eEnd) break;
                        if (et == 0x0010 && el >= 3) {
                            const uint8_t *ap = mb + ep;
                            if ((el >= 5 && ap[0] == 0 && ap[1] == 3 && ap[2] == 2 && ap[3] == 'h' && ap[4] == '2') || (ap[0] == 2 && ap[1] == 'h' && ap[2] == '2')) t_alpn_h2 = 1;
                        }
                        ep += el;
                    }
                }
                sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml));
            } else if (mt == 4 && !t_tls13) {     /* NewSessionTicket */
                sha256_update(&t_hs, t_hsbuf + off, (size_t)(4 + ml));
            }
            off += 4 + ml;
        }
        if (off > 0) {
            memmove(t_hsbuf, t_hsbuf + off, (size_t)(t_hslen - off));
            t_hslen -= off;
        }
    }
}

int WJZKernel_tls_negotiated_version(void) { return t_ready ? (t_tls13 ? 0x0304 : 0x0303) : t_last_ver; }
int WJZKernel_tls_alpn_h2(void) { return t_alpn_h2; }
void WJZKernel_tls_set_offer_h2(int on) { t_offer_h2 = on ? 1 : 0; }
int WJZKernel_tls_ready(void) { return t_ready; }

int WJZKernel_tls_write(const void *data, int len) {
    if (!t_ready) return -1;
    const uint8_t *p = (const uint8_t *)data;
    while (len > 0) {
        int take = len > 8192 ? 8192 : len;
        if (send_record(23, p, take) != 0) return -1;
        p += take;
        len -= take;
    }
    return 0;
}

int WJZKernel_tls_read(void *buf, int max) {
    if (!t_ready) return -1;
    if (t_app_off < t_app_len) {
        int n = t_app_len - t_app_off;
        if (n > max) n = max;
        memcpy(buf, t_app + t_app_off, (size_t)n);
        t_app_off += n;
        return n;
    }

    for (;;) {
        int type;
        uint8_t payload[REC_MAX];
        int n = read_record(&type, payload, (int)sizeof(payload));
        if (n < 0) return -1;
        if (type == 23) {
            if (n == 0) continue;
            if (n > max) {
                memcpy(buf, payload, (size_t)max);
                memcpy(t_app, payload + max, (size_t)(n - max));
                t_app_len = n - max;
                t_app_off = 0;
                return max;
            }
            memcpy(buf, payload, (size_t)n);
            return n;
        }
        if (type == 21) return -1;               /* alert (含 close_notify) */
        if (type == 20) { t_enc_in = 1; t_seq_in = 0; }
    }
}

void WJZKernel_tls_close(void) {
    t_ready = 0;
    t_tls13 = 0;
    t_enc_out = t_enc_in = 0;
    t_app_len = t_app_off = 0;
}
