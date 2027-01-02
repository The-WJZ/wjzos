/* tls_x509.c — 极简 TLS 证书链校验（X.509 DER + 大数 RSA/ECDSA + 内置根 + 主机名）
 *
 * 支持: RSA PKCS#1 v1.5 (SHA-256/SHA-384), ECDSA P-256/P-384 (SHA-256/SHA-384),
 *       证书有效期、CA 基本约束、SAN/CN 主机名校验、内置根信任锚。
 * 明确不支持: RSA-PSS, SHA-1, Ed25519, CRL/OCSP, 名称约束, 证书透明。 */
#include <stdint.h>
#include <string.h>
#include "tls_roots.h"

#ifdef WJZ_X509_HOST_TEST
#include <time.h>
extern long long _time64(long long *t);
static int64_t now_sec(void) { return (int64_t)_time64(0); }
#else
#include "WJZKernel.h"
static int64_t now_sec(void) {
    struct timespec ts;
    WJZKernel_timer_realtime(&ts);
    return (int64_t)ts.tv_sec;
}
#endif

/* ═══════════════════════════════════════════════════════════════
 *  SHA-256 / SHA-384
 * ═══════════════════════════════════════════════════════════════ */
typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; int n; } sha256_t;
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
        w[i] = ((uint32_t)p[i*4]<<24)|((uint32_t)p[i*4+1]<<16)|((uint32_t)p[i*4+2]<<8)|p[i*4+3];
    for (int i = 16; i < 64; i++) {
        uint32_t a = ROR32(w[i-15],7)^ROR32(w[i-15],18)^(w[i-15]>>3);
        uint32_t b = ROR32(w[i-2],17)^ROR32(w[i-2],19)^(w[i-2]>>10);
        w[i] = w[i-16] + a + w[i-7] + b;
    }
    uint32_t a=c->h[0],b=c->h[1],cc=c->h[2],d=c->h[3],e=c->h[4],f=c->h[5],g=c->h[6],h=c->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = ROR32(e,6)^ROR32(e,11)^ROR32(e,25);
        uint32_t ch = (e&f)^(~e&g);
        uint32_t t1 = h + S1 + ch + K256[i] + w[i];
        uint32_t S0 = ROR32(a,2)^ROR32(a,13)^ROR32(a,22);
        uint32_t maj = (a&b)^(a&cc)^(b&cc);
        uint32_t t2 = S0 + maj;
        h=g; g=f; f=e; e=d+t1; d=cc; cc=b; b=a; a=t1+t2;
    }
    c->h[0]+=a;c->h[1]+=b;c->h[2]+=cc;c->h[3]+=d;c->h[4]+=e;c->h[5]+=f;c->h[6]+=g;c->h[7]+=h;
}
static void sha256_init(sha256_t *c) {
    c->h[0]=0x6a09e667;c->h[1]=0xbb67ae85;c->h[2]=0x3c6ef372;c->h[3]=0xa54ff53a;
    c->h[4]=0x510e527f;c->h[5]=0x9b05688c;c->h[6]=0x1f83d9ab;c->h[7]=0x5be0cd19;
    c->len=0;c->n=0;
}
static void sha256_update(sha256_t *c, const void *data, size_t len) {
    const uint8_t *p=(const uint8_t*)data; c->len += len;
    while (len > 0) {
        int take = 64 - c->n; if ((size_t)take > len) take=(int)len;
        memcpy(c->buf+c->n,p,(size_t)take); c->n+=take; p+=take; len-=(size_t)take;
        if (c->n==64) { sha256_block(c,c->buf); c->n=0; }
    }
}
static void sha256_final(sha256_t *c, uint8_t out[32]) {
    uint64_t bits = c->len * 8; uint8_t pad=0x80, z=0;
    sha256_update(c,&pad,1); while (c->n!=56) sha256_update(c,&z,1);
    uint8_t lb[8]; for(int i=0;i<8;i++) lb[i]=(uint8_t)(bits>>(56-i*8));
    sha256_update(c,lb,8);
    for(int i=0;i<8;i++){out[i*4]=(uint8_t)(c->h[i]>>24);out[i*4+1]=(uint8_t)(c->h[i]>>16);out[i*4+2]=(uint8_t)(c->h[i]>>8);out[i*4+3]=(uint8_t)c->h[i];}
}
static void sha256_buf(const void *d, size_t n, uint8_t out[32]) { sha256_t c; sha256_init(&c); sha256_update(&c,d,n); sha256_final(&c,out); }

/* SHA-384 */
typedef struct { uint64_t h[8]; uint64_t len; uint8_t buf[128]; int n; } sha384_t;
static const uint64_t K512[80] = {
    0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,
    0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,
    0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,
    0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL
};
#define ROR64(x,n) (((x) >> (n)) | ((x) << (64 - (n))))
static void sha384_block(sha384_t *c, const uint8_t *p) {
    uint64_t w[80];
    for (int i=0;i<16;i++) { uint64_t v=0; for(int j=0;j<8;j++) v=(v<<8)|p[i*8+j]; w[i]=v; }
    for (int i=16;i<80;i++) {
        uint64_t s0=ROR64(w[i-15],1)^ROR64(w[i-15],8)^(w[i-15]>>7);
        uint64_t s1=ROR64(w[i-2],19)^ROR64(w[i-2],61)^(w[i-2]>>6);
        w[i]=w[i-16]+s0+w[i-7]+s1;
    }
    uint64_t a=c->h[0],b=c->h[1],cc=c->h[2],d=c->h[3],e=c->h[4],f=c->h[5],g=c->h[6],h=c->h[7];
    for (int i=0;i<80;i++) {
        uint64_t S1=ROR64(e,14)^ROR64(e,18)^ROR64(e,41);
        uint64_t ch=(e&f)^(~e&g);
        uint64_t t1=h+S1+ch+K512[i]+w[i];
        uint64_t S0=ROR64(a,28)^ROR64(a,34)^ROR64(a,39);
        uint64_t maj=(a&b)^(a&cc)^(b&cc);
        uint64_t t2=S0+maj;
        h=g;g=f;f=e;e=d+t1;d=cc;cc=b;b=a;a=t1+t2;
    }
    c->h[0]+=a;c->h[1]+=b;c->h[2]+=cc;c->h[3]+=d;c->h[4]+=e;c->h[5]+=f;c->h[6]+=g;c->h[7]+=h;
}
static void sha384_init(sha384_t *c) {
    c->h[0]=0xcbbb9d5dc1059ed8ULL;c->h[1]=0x629a292a367cd507ULL;c->h[2]=0x9159015a3070dd17ULL;c->h[3]=0x152fecd8f70e5939ULL;
    c->h[4]=0x67332667ffc00b31ULL;c->h[5]=0x8eb44a8768581511ULL;c->h[6]=0xdb0c2e0d64f98fa7ULL;c->h[7]=0x47b5481dbefa4fa4ULL;
    c->len=0;c->n=0;
}
static void sha384_update(sha384_t *c, const void *data, size_t len) {
    const uint8_t *p=(const uint8_t*)data; c->len+=len;
    while (len>0) {
        int take=128-c->n; if((size_t)take>len) take=(int)len;
        memcpy(c->buf+c->n,p,(size_t)take); c->n+=take; p+=take; len-=(size_t)take;
        if(c->n==128){sha384_block(c,c->buf);c->n=0;}
    }
}
static void sha384_final(sha384_t *c, uint8_t out[48]) {
    uint64_t bits=c->len*8; uint8_t pad=0x80,z=0;
    sha384_update(c,&pad,1); while(c->n!=112) sha384_update(c,&z,1);
    uint8_t lb[16]; memset(lb,0,8); for(int i=0;i<8;i++) lb[8+i]=(uint8_t)(bits>>(56-i*8));
    sha384_update(c,lb,16);
    for(int i=0;i<6;i++) for(int j=0;j<8;j++) out[i*8+j]=(uint8_t)(c->h[i]>>(56-j*8));
}
static void sha384_buf(const void *d, size_t n, uint8_t out[48]) { sha384_t c; sha384_init(&c); sha384_update(&c,d,n); sha384_final(&c,out); }

/* ═══════════════════════════════════════════════════════════════
 *  大数 / Montgomery（最多 4352 bit，支持 RSA-4096 与 P-384）
 * ═══════════════════════════════════════════════════════════════ */
#define XL 136
typedef struct { uint32_t d[XL]; int n; } Big;
static void bz(Big *a) { memset(a,0,sizeof(*a)); a->n=0; }
static void btrim(Big *a) { while (a->n>0 && a->d[a->n-1]==0) a->n--; }
static void bset32(Big *a, uint32_t v) { memset(a,0,sizeof(*a)); if(v){a->d[0]=v;a->n=1;} }
static void bcp(Big *d, const Big *s) { *d=*s; }
static int bcm(const Big *a, const Big *b) {
    if (a->n!=b->n) return a->n<b->n?-1:1;
    for (int i=a->n-1;i>=0;i--) if (a->d[i]!=b->d[i]) return a->d[i]<b->d[i]?-1:1;
    return 0;
}
static int badd(Big *r, const Big *a, const Big *b) {
    int n=a->n>b->n?a->n:b->n; uint64_t c=0;
    for (int i=0;i<n;i++) { uint64_t s=c+(i<a->n?a->d[i]:0)+(i<b->n?b->d[i]:0); r->d[i]=(uint32_t)s; c=s>>32; }
    r->n=n;
    if (c && n<XL) { r->d[n]=(uint32_t)c; r->n=n+1; }
    btrim(r); return (int)c;
}
/* r = a - b, 假定 a>=b; 返回借位 */
static int bsub(Big *r, const Big *a, const Big *b) {
    int64_t borrow=0; int n=a->n;
    for (int i=0;i<n;i++) {
        int64_t s=(int64_t)a->d[i] - (i<b->n?b->d[i]:0) - borrow;
        if (s<0) { s += 1LL<<32; borrow=1; } else borrow=0;
        r->d[i]=(uint32_t)s;
    }
    r->n=n; btrim(r); return (int)borrow;
}
static void bshl1(Big *a) {
    uint32_t carry=0;
    for (int i=0;i<a->n;i++){ uint32_t nc=a->d[i]>>31; a->d[i]=(a->d[i]<<1)|carry; carry=nc; }
    if (carry && a->n<XL){ a->d[a->n++]=carry; }
}
static void bfrom_bytes(Big *a, const uint8_t *p, int len) {
    bz(a);
    while (len>0 && *p==0) { p++; len--; }
    int words=(len+3)/4;
    if (words>XL) words=XL;
    a->n=words;
    for (int i=0;i<words;i++) {
        uint32_t v=0; int base=len-(i+1)*4;
        for (int j=0;j<4;j++){ int idx=base+j; v<<=8; if(idx>=0 && idx<len) v|=p[idx]; }
        a->d[i]=v;
    }
    btrim(a);
}
static int bbit(const Big *a, int i) { int w=i>>5; return (w<a->n)?((a->d[w]>>(i&31))&1):0; }
static int bbits(const Big *a) { if (!a->n) return 0; uint32_t v=a->d[a->n-1]; int b=0; while(v){b++;v>>=1;} return (a->n-1)*32+b; }
static void bto_bytes(const Big *a, uint8_t *out, int len) {
    memset(out,0,(size_t)len);
    for (int i=0;i<len;i++) {
        int byte=i; int w=byte>>2; int shift=(byte&3)*8;
        uint8_t v=(w<a->n)?(uint8_t)(a->d[w]>>shift):0;
        out[len-1-i]=v;
    }
}
typedef struct { Big m; int n; uint32_t n0inv; Big r2; } Mont;
static void mont_init(Mont *c, const Big *m) {
    bcp(&c->m,m); c->n=m->n;
    uint32_t inv=1, m0=m->d[0];
    for (int i=0;i<5;i++) inv *= 2u - m0*inv;
    c->n0inv = (uint32_t)(0u - inv);
    Big x; bset32(&x,1);
    int bits=c->n*32;
    for (int i=0;i<2*bits;i++) { bshl1(&x); if (bcm(&x,&c->m)>=0) bsub(&x,&x,&c->m); }
    bcp(&c->r2,&x);
}
static void mont_mul(const Mont *c, const Big *a, const Big *b, Big *out) {
    int n=c->n;
    uint32_t t[XL+2]; memset(t,0,sizeof(uint32_t)*(size_t)(n+2));
    for (int i=0;i<n;i++) {
        uint64_t carry=0; uint32_t ai=i<a->n?a->d[i]:0;
        for (int j=0;j<n;j++) {
            uint64_t sum=(uint64_t)t[j]+(uint64_t)ai*(j<b->n?b->d[j]:0)+carry;
            t[j]=(uint32_t)sum; carry=sum>>32;
        }
        uint64_t sum=(uint64_t)t[n]+carry; t[n]=(uint32_t)sum; t[n+1]=(uint32_t)(sum>>32);
        uint32_t u=(uint32_t)(t[0]*c->n0inv);
        carry=((uint64_t)t[0]+(uint64_t)u*c->m.d[0])>>32;
        for (int j=1;j<n;j++) {
            uint64_t s=(uint64_t)t[j]+(uint64_t)u*c->m.d[j]+carry;
            t[j-1]=(uint32_t)s; carry=s>>32;
        }
        sum=(uint64_t)t[n]+carry; t[n-1]=(uint32_t)sum; t[n]=(uint32_t)(sum>>32)+t[n+1]; t[n+1]=0;
    }
    bz(out);
    for (int i=0;i<n;i++) out->d[i]=t[i];
    out->n=n;
    if (t[n] || bcm(out,&c->m)>=0) { Big tmp; bsub(&tmp,out,&c->m); *out=tmp; }
    btrim(out);
}
static void mont_pow(const Mont *c, const Big *base, const Big *exp, Big *out) {
    Big one; bset32(&one,1);
    Big x, res; mont_mul(c,base,&c->r2,&x); mont_mul(c,&one,&c->r2,&res);
    int nb=bbits(exp);
    for (int i=nb-1;i>=0;i--) {
        Big t; mont_mul(c,&res,&res,&t); bcp(&res,&t);
        if (bbit(exp,i)) { mont_mul(c,&res,&x,&t); bcp(&res,&t); }
    }
    mont_mul(c,&res,&one,out);
}
static void mod_sub_bn(Big *a, const Big *m) { while (bcm(a,m)>=0) bsub(a,a,m); }
static void mont_inv(const Mont *c, const Big *a, Big *out) {
    Big exp; bcp(&exp,&c->m); Big two; bset32(&two,2); bsub(&exp,&exp,&two);
    mont_pow(c,a,&exp,out);
}
static void mod_mul(const Mont *c, const Big *a, const Big *b, Big *out) {
    Big x,y; bcp(&x,a); bcp(&y,b);
    mont_mul(c,&x,&c->r2,&x); mont_mul(c,&y,&c->r2,&y);
    Big r, one; mont_mul(c,&x,&y,&r); bset32(&one,1); mont_mul(c,&r,&one,out);
}

/* ═══════════════════════════════════════════════════════════════
 *  ECDSA P-256 / P-384
 * ═══════════════════════════════════════════════════════════════ */
static int hex_nib(char c){ if(c>='0'&&c<='9')return c-'0'; if(c>='a'&&c<='f')return c-'a'+10; if(c>='A'&&c<='F')return c-'A'+10; return 0; }
static void bfrom_hex(Big *a, const char *h) {
    int n=(int)strlen(h); uint8_t tmp[64]; int o=0;
    if (n&1) { tmp[o++]=(uint8_t)hex_nib(h[0]&0xff); }
    for (int i=n&1;i+1<n;i+=2) tmp[o++]=(uint8_t)((hex_nib(h[i])<<4)|hex_nib(h[i+1]));
    bfrom_bytes(a,tmp,o);
}
typedef struct {
    int bits; int nbytes;
    Big p, b, gx, gy, n;
    Mont fp, fn;
} Curve;
static const char *P256_P="ffffffff00000001000000000000000000000000ffffffffffffffffffffffff";
static const char *P256_B="5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b";
static const char *P256_GX="6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296";
static const char *P256_GY="4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5";
static const char *P256_N="ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551";
static const char *P384_P="fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000ffffffff";
static const char *P384_B="b3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875ac656398d8a2ed19d2a85c8edd3ec2aef";
static const char *P384_GX="aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7";
static const char *P384_GY="3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f";
static const char *P384_N="ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973";
static int curve_init(Curve *c, int which) {
    memset(c,0,sizeof(*c));
    c->bits = which==0?256:384; c->nbytes=c->bits/8;
    const char *ps = which==0?P256_P:P384_P, *bs=which==0?P256_B:P384_B;
    const char *gx=which==0?P256_GX:P384_GX, *gy=which==0?P256_GY:P384_GY, *ns=which==0?P256_N:P384_N;
    bfrom_hex(&c->p,ps); bfrom_hex(&c->b,bs); bfrom_hex(&c->gx,gx); bfrom_hex(&c->gy,gy); bfrom_hex(&c->n,ns);
    if ((c->p.d[0]&1)==0) return -1;
    mont_init(&c->fp,&c->p); mont_init(&c->fn,&c->n);
    return 0;
}
static void fp_add(const Curve *c, const Big *a, const Big *b, Big *r) { badd(r,a,b); if(bcm(r,&c->p)>=0) bsub(r,r,&c->p); }
static void fp_sub(const Curve *c, const Big *a, const Big *b, Big *r) { if(bcm(a,b)>=0) bsub(r,a,b); else { Big t; badd(&t,a,&c->p); bsub(r,&t,b);} }
static void fp_mul(const Curve *c, const Big *a, const Big *b, Big *r) {
    Big x,y,t,one; bcp(&x,a); bcp(&y,b); mont_mul(&c->fp,&x,&c->fp.r2,&x); mont_mul(&c->fp,&y,&c->fp.r2,&y);
    mont_mul(&c->fp,&x,&y,&t); bset32(&one,1); mont_mul(&c->fp,&t,&one,r);
}
static void fp_sqr(const Curve *c, const Big *a, Big *r) { fp_mul(c,a,a,r); }
static void fp_inv(const Curve *c, const Big *a, Big *r) { mont_inv(&c->fp,a,r); }
/* a = -3 mod p */
static void curve_a(const Curve *c, Big *a) {
    Big three; bset32(&three,3);
    Big tmp; bsub(&tmp,&c->p,&three); /* p-3 */
    if (bcm(&tmp,&c->p)>=0) bsub(&tmp,&tmp,&c->p);
    bcp(a,&tmp);
}
typedef struct { Big X,Y,Z; int inf; } JP;
static void jp_inf(JP *p){ bz(&p->X); bz(&p->Y); bz(&p->Z); p->inf=1; }
static void jp_double(const Curve *c, const JP *p, JP *r) {
    if (p->inf) { *r=*p; return; }
    Big A,B,C,D,E,F,t1,t2,three,X3,Y3,Z3;
    Big a; curve_a(c,&a);
    /* A = X^2, B = Y^2, C = B^2, D = 2*((X+B)^2 - A - C), E = 3*A + a*Z^4, F = E^2 */
    fp_sqr(c,&p->X,&A); fp_sqr(c,&p->Y,&B); fp_sqr(c,&B,&C);
    fp_add(c,&p->X,&B,&t1); fp_sqr(c,&t1,&t1); fp_sub(c,&t1,&A,&t1); fp_sub(c,&t1,&C,&t1); fp_add(c,&t1,&t1,&D);
    bset32(&three,3); fp_mul(c,&A,&three,&t1);
    fp_sqr(c,&p->Z,&t2); fp_sqr(c,&t2,&t2); fp_mul(c,&t2,&a,&t2); fp_add(c,&t1,&t2,&E);
    fp_sqr(c,&E,&F);
    /* X3 = F - 2*D */
    fp_add(c,&D,&D,&t1); fp_sub(c,&F,&t1,&X3);
    /* Y3 = E*(D - X3) - 8*C */
    fp_sub(c,&D,&X3,&t1); fp_mul(c,&E,&t1,&t1); fp_add(c,&C,&C,&t2); fp_add(c,&t2,&t2,&t2); fp_add(c,&t2,&t2,&t2);
    fp_sub(c,&t1,&t2,&Y3);
    /* Z3 = 2*Y*Z */
    fp_mul(c,&p->Y,&p->Z,&t1); fp_add(c,&t1,&t1,&Z3);
    r->X=X3; r->Y=Y3; r->Z=Z3; r->inf=0;
}
static void jp_add(const Curve *c, const JP *p, const JP *q, JP *r) {
    if (p->inf) { *r=*q; return; }
    if (q->inf) { *r=*p; return; }
    Big Z1Z1,Z2Z2,U1,U2,S1,S2,H,R,HH,HHH,V,X3,Y3,Z3,t1,t2;
    fp_sqr(c,&p->Z,&Z1Z1); fp_sqr(c,&q->Z,&Z2Z2);
    fp_mul(c,&p->X,&Z2Z2,&U1); fp_mul(c,&q->X,&Z1Z1,&U2);
    fp_mul(c,&p->Y,&Z2Z2,&t1); fp_mul(c,&t1,&q->Z,&S1);
    fp_mul(c,&q->Y,&Z1Z1,&t2); fp_mul(c,&t2,&p->Z,&S2);
    if (bcm(&U1,&U2)==0) { if (bcm(&S1,&S2)==0) { jp_double(c,p,r); return; } jp_inf(r); return; }
    fp_sub(c,&U2,&U1,&H); fp_sub(c,&S2,&S1,&R);
    fp_sqr(c,&H,&HH); fp_mul(c,&H,&HH,&HHH); fp_mul(c,&U1,&HH,&V);
    fp_sqr(c,&R,&t1); fp_sub(c,&t1,&HHH,&t1); fp_add(c,&V,&V,&t2); fp_sub(c,&t1,&t2,&X3);
    fp_sub(c,&V,&X3,&t1); fp_mul(c,&R,&t1,&t1); fp_mul(c,&S1,&HHH,&t2); fp_sub(c,&t1,&t2,&Y3);
    fp_mul(c,&p->Z,&q->Z,&t1); fp_mul(c,&t1,&H,&Z3);
    r->X=X3; r->Y=Y3; r->Z=Z3; r->inf=0;
}
static void jp_add_affine(const Curve *c, const JP *p, const Big *x2, const Big *y2, JP *r) {
    if (p->inf) { r->X=*x2; r->Y=*y2; bset32(&r->Z,1); r->inf=0; return; }
    Big Z1Z1,U2,S2,H,R,HH,HHH,V,X3,Y3,Z3,t1,t2;
    fp_sqr(c,&p->Z,&Z1Z1); fp_mul(c,x2,&Z1Z1,&U2);
    fp_mul(c,y2,&Z1Z1,&t1); fp_mul(c,&t1,&p->Z,&S2);
    fp_sub(c,&U2,&p->X,&H); fp_sub(c,&S2,&p->Y,&R);
    if (bcm(&H, &(Big){0})==0) {
        if (bcm(&R, &(Big){0})==0) { jp_double(c,p,r); return; }
        jp_inf(r); return;
    }
    fp_sqr(c,&H,&HH); fp_mul(c,&H,&HH,&HHH); fp_mul(c,&p->X,&HH,&V);
    fp_sqr(c,&R,&t1); fp_sub(c,&t1,&HHH,&t1); fp_add(c,&V,&V,&t2); fp_sub(c,&t1,&t2,&X3);
    fp_sub(c,&V,&X3,&t1); fp_mul(c,&R,&t1,&t1); fp_mul(c,&p->Y,&HHH,&t2); fp_sub(c,&t1,&t2,&Y3);
    fp_mul(c,&p->Z,&H,&Z3);
    r->X=X3; r->Y=Y3; r->Z=Z3; r->inf=0;
}
static void ec_mul_affine(const Curve *c, const Big *k, const Big *ax, const Big *ay, JP *out) {
    jp_inf(out);
    int nb=bbits(k);
    for (int i=nb-1;i>=0;i--) {
        JP d; jp_double(c,out,&d); *out=d;
        if (bbit(k,i)) { JP s; jp_add_affine(c,out,ax,ay,&s); *out=s; }
    }
}
static void ec_to_affine_x(const Curve *c, const JP *p, Big *xout) {
    Big zi, zi2; fp_inv(c,&p->Z,&zi); fp_sqr(c,&zi,&zi2); fp_mul(c,&p->X,&zi2,xout);
}
/* 解析 DER ECDSA-Sig-Value 并验签; hash 已算好 */
static int ecdsa_verify(int which, const uint8_t *qx, int qxlen, const uint8_t *qy, int qylen,
                        const uint8_t *hash, int hlen, const uint8_t *sig, int siglen) {
    Curve c; if (curve_init(&c,which)!=0) return -1;
    Big X,Y; bfrom_bytes(&X,qx,qxlen); bfrom_bytes(&Y,qy,qylen);
    if (bcm(&X,&c.p)>=0 || bcm(&Y,&c.p)>=0) return -1;
    /* 校验点在曲线上: y^2 = x^3 + a x + b */
    Big y2,x2,x3,ax,rhs,tmp; fp_sqr(&c,&Y,&y2); fp_sqr(&c,&X,&x2); fp_mul(&c,&x2,&X,&x3);
    Big a; curve_a(&c,&a); fp_mul(&c,&a,&X,&ax); fp_add(&c,&ax,&c.b,&tmp); fp_add(&c,&x3,&tmp,&rhs);
    if (bcm(&y2,&rhs)!=0) return -10;
    /* 解析 sig SEQUENCE { INTEGER r, INTEGER s } */
    int off=0; uint8_t tag; const uint8_t *v; int vl;
    #define DER_NEXT(o,t,vv,ll) do { \
        if ((o)+2>siglen) return -1; t=sig[(o)]; int L=sig[(o)+1]; int H=2; \
        if (L&0x80){ int k=L&0x7f; if(k==0||k>3||(o)+2+k>siglen) return -1; L=0; for(int ii=0;ii<k;ii++) L=(L<<8)|sig[(o)+2+ii]; H=2+k; } \
        if (L<0 || (o)+H+L>siglen) return -1; vv=sig+(o)+H; ll=L; (o)+=H+L; \
    } while(0)
    DER_NEXT(off,tag,v,vl); if (tag!=0x30) return -1;
    int innerEnd=off; off=(int)(v-sig); int seqEnd=off+vl;
    const uint8_t *rv,*sv; int rl,sl;
    DER_NEXT(off,tag,rv,rl); if (tag!=0x02) return -1;
    DER_NEXT(off,tag,sv,sl); if (tag!=0x02) return -1;
    while (rl>0 && *rv==0){rv++;rl--;} while (sl>0 && *sv==0){sv++;sl--;}
    Big r,s; bfrom_bytes(&r,rv,rl); bfrom_bytes(&s,sv,sl);
    if (!r.n || !s.n || bcm(&r,&c.n)>=0 || bcm(&s,&c.n)>=0) return -12;
    /* z = hash (同曲线位数) */
    Big z; bfrom_bytes(&z,hash,hlen); if (hlen*8>c.bits) { /* P-384/SHA384 same */ }
    mod_sub_bn(&z,&c.n);
    /* w = s^-1 mod n; u1 = z*w mod n; u2 = r*w mod n */
    Big w,u1,u2;
    mont_inv(&c.fn,&s,&w);
    mod_mul(&c.fn,&z,&w,&u1); mod_mul(&c.fn,&r,&w,&u2);
    JP p1,p2,sum; ec_mul_affine(&c,&u1,&c.gx,&c.gy,&p1); ec_mul_affine(&c,&u2,&X,&Y,&p2);
    jp_add(&c,&p1,&p2,&sum);
    if (sum.inf) return -13;
    Big x; ec_to_affine_x(&c,&sum,&x);
    mod_sub_bn(&x,&c.n);
    if (bcm(&x,&r)!=0) { return -14; }
    (void)innerEnd;(void)seqEnd;(void)qxlen;(void)qylen;(void)qx;(void)qy;(void)qylen;
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  RSA PKCS#1 v1.5
 * ═══════════════════════════════════════════════════════════════ */
static int rsa_verify(const uint8_t *nbytes, int nlen, const uint8_t *ebytes, int elen,
                      const uint8_t *sig, int siglen, int hash_id, const uint8_t *hash, int hlen) {
    Big n,e,s; bfrom_bytes(&n,nbytes,nlen); bfrom_bytes(&e,ebytes,elen); bfrom_bytes(&s,sig,siglen);
    if (!n.n || !(n.d[0]&1) || !e.n || bcm(&s,&n)>=0) return -1;
    int k=nlen; if (k<64 || k>512) return -1;
    Mont c; mont_init(&c,&n);
    Big m; mont_pow(&c,&s,&e,&m);
    uint8_t em[520]; if (k>(int)sizeof(em)) return -1;
    bto_bytes(&m,em,k);
    static const uint8_t di256[]={0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20};
    static const uint8_t di384[]={0x30,0x41,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x02,0x05,0x00,0x04,0x30};
    const uint8_t *di = hash_id==256?di256:di384; int dil = hash_id==256?(int)sizeof(di256):(int)sizeof(di384);
    if (k < 3 + dil + hlen) return -1;
    int ps = k - 3 - dil - hlen;
    if (em[0]!=0x00 || em[1]!=0x01) return -1;
    for (int i=2;i<2+ps;i++) if (em[i]!=0xff) return -1;
    if (em[2+ps]!=0x00) return -1;
    if (memcmp(em+3+ps,di,(size_t)dil)!=0) return -1;
    if (memcmp(em+3+ps+dil,hash,(size_t)hlen)!=0) return -1;
    return 0;
}


/* RSA-PSS (MGF1-SHA256, salt len = 32) 验签：TLS 1.3 CertificateVerify */
static void mgf1_sha256(const uint8_t *seed, int slen, uint8_t *out, int olen) {
    uint32_t ctr = 0; int off = 0;
    while (off < olen) {
        uint8_t buf[128]; int n = 0;
        if (slen > 100) slen = 100;
        memcpy(buf, seed, (size_t)slen); n = slen;
        buf[n++] = (uint8_t)(ctr >> 24); buf[n++] = (uint8_t)(ctr >> 16);
        buf[n++] = (uint8_t)(ctr >> 8);  buf[n++] = (uint8_t)ctr;
        uint8_t h[32]; sha256_buf(buf, (size_t)n, h);
        int take = olen - off; if (take > 32) take = 32;
        memcpy(out + off, h, (size_t)take); off += take; ctr++;
    }
}
static int rsa_pss_verify(const uint8_t *nbytes, int nlen, const uint8_t *ebytes, int elen,
                          const uint8_t *sig, int siglen, const uint8_t *hash, int hlen) {
    Big n, e, sv; bfrom_bytes(&n, nbytes, nlen); bfrom_bytes(&e, ebytes, elen); bfrom_bytes(&sv, sig, siglen);
    if (!n.n || !(n.d[0] & 1) || !e.n || bcm(&sv, &n) >= 0) return -1;
    int k = nlen; if (k < 64 || k > 512) return -1;
    if (siglen > k) return -1;
    Mont c; mont_init(&c, &n);
    Big m; mont_pow(&c, &sv, &e, &m);
    uint8_t em[520]; if (k > (int)sizeof(em)) return -1;
    bto_bytes(&m, em, k);
    if (em[k - 1] != 0xBC) return -1;
    int emBits = bbits(&n) - 1;
    int emLen = (emBits + 7) / 8;
    if (emLen != k) { /* left-most bytes must be zero */
        if (emLen > k) return -1;
    }
    int dbLen = k - hlen - 1;
    if (dbLen < hlen + 2) return -1;
    const uint8_t *H = em + dbLen;
    uint8_t dbMask[520];
    mgf1_sha256(H, hlen, dbMask, dbLen);
    uint8_t DB[520];
    for (int i = 0; i < dbLen; i++) DB[i] = (uint8_t)(em[i] ^ dbMask[i]);
    int topClear = 8 * k - emBits;
    if (topClear > 0) {
        uint8_t mask = (uint8_t)(0xFF >> topClear);
        if ((em[0] & (uint8_t)(~mask)) != 0) return -1;
        DB[0] &= mask;
    }
    int sep = dbLen - hlen - 1;
    if (sep < 0) return -1;
    for (int i = 0; i < sep; i++) if (DB[i] != 0) return -1;
    if (DB[sep] != 0x01) return -1;
    const uint8_t *salt = DB + sep + 1;
    uint8_t m2[8 + 32 + 32]; memset(m2, 0, 8);
    memcpy(m2 + 8, hash, (size_t)hlen);
    memcpy(m2 + 8 + hlen, salt, 32);
    uint8_t Hp[32]; sha256_buf(m2, (size_t)(8 + hlen + 32), Hp);
    uint8_t diff = 0; for (int i = 0; i < 32; i++) diff |= (uint8_t)(Hp[i] ^ H[i]);
    return diff ? -1 : 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  ASN.1 / X.509
 * ═══════════════════════════════════════════════════════════════ */
static int der_tlv(const uint8_t *b, int n, int *off, uint8_t *tag, const uint8_t **val, int *vlen) {
    if (*off+2>n) return -1;
    uint8_t t=b[*off]; int l=b[*off+1]; int h=2;
    if (l&0x80) {
        int k=l&0x7f; if (k==0||k>3||*off+2+k>n) return -1;
        l=0; for(int i=0;i<k;i++) l=(l<<8)|b[*off+2+i]; h=2+k;
    }
    if (l<0 || *off+h+l>n) return -1;
    *tag=t; *val=b+*off+h; *vlen=l; *off += h+l; return 0;
}
static int oid_eq(const uint8_t *v, int l, const uint8_t *exp, int el) {
    return l==el && memcmp(v,exp,(size_t)l)==0;
}
static const uint8_t OID_RSA[]={0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x01};
static const uint8_t OID_EC[]={0x2a,0x86,0x48,0xce,0x3d,0x02,0x01};
static const uint8_t OID_P256[]={0x2a,0x86,0x48,0xce,0x3d,0x03,0x01,0x07};
static const uint8_t OID_P384[]={0x2b,0x81,0x04,0x00,0x22};
static const uint8_t OID_ECDSA_SHA256[]={0x2a,0x86,0x48,0xce,0x3d,0x04,0x03,0x02};
static const uint8_t OID_ECDSA_SHA384[]={0x2a,0x86,0x48,0xce,0x3d,0x04,0x03,0x03};
static const uint8_t OID_RSA_SHA256[]={0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x0b};
static const uint8_t OID_RSA_SHA384[]={0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x0c};
static const uint8_t OID_BASIC[]={0x55,0x1d,0x13};
static const uint8_t OID_KU[]={0x55,0x1d,0x0f};
static const uint8_t OID_SAN[]={0x55,0x1d,0x11};
static const uint8_t OID_CN[]={0x55,0x04,0x03};

typedef struct {
    const uint8_t *der; int der_len;
    const uint8_t *tbs; int tbs_len;
    const uint8_t *issuer; int issuer_len;
    const uint8_t *subject; int subject_len;
    const uint8_t *sig; int sig_len;
    int sig_kind;   /* 1=ecdsa-sha256 2=ecdsa-sha384 3=rsa-sha256 4=rsa-sha384 */
    int pub_kind;   /* 1=ec 2=rsa */
    int curve;      /* 0=p256 1=p384 */
    const uint8_t *qx; int qxlen; const uint8_t *qy; int qylen;
    const uint8_t *rn; int rnlen; const uint8_t *re; int relen;
    int is_ca, key_cert_sign;
    const uint8_t *san; int san_len;
    const uint8_t *cn; int cn_len;
    int64_t not_before, not_after;
} X509;

static int64_t days_from_civil(int y, int m, int d) {
    y -= m<=2; int era=(y>=0?y:y-399)/400; int yoe=y-era*400;
    int doy=(153*(m+(m>2?-3:9))+2)/5+d-1; int doe=yoe*365+yoe/4-yoe/100+doy;
    return (int64_t)era*146097 + doe - 719468;
}
static int parse_cert_time(const uint8_t *v, int l, int64_t *out) {
    int y,m,d,hh,mm,ss; char buf[24];
    if (l==13) {
        memcpy(buf,v,13); buf[13]=0;
        y=(buf[0]-'0')*10+(buf[1]-'0'); if (y>=50) y+=1900; else y+=2000;
        m=(buf[2]-'0')*10+(buf[3]-'0'); d=(buf[4]-'0')*10+(buf[5]-'0');
        hh=(buf[6]-'0')*10+(buf[7]-'0'); mm=(buf[8]-'0')*10+(buf[9]-'0'); ss=(buf[10]-'0')*10+(buf[11]-'0');
    } else if (l==15) {
        memcpy(buf,v,15); buf[15]=0;
        y=(buf[0]-'0')*1000+(buf[1]-'0')*100+(buf[2]-'0')*10+(buf[3]-'0');
        m=(buf[4]-'0')*10+(buf[5]-'0'); d=(buf[6]-'0')*10+(buf[7]-'0');
        hh=(buf[8]-'0')*10+(buf[9]-'0'); mm=(buf[10]-'0')*10+(buf[11]-'0'); ss=(buf[12]-'0')*10+(buf[13]-'0');
    } else return -1;
    *out = days_from_civil(y,m,d)*86400LL + hh*3600LL + mm*60LL + ss;
    return 0;
}
static int parse_alg(const uint8_t *v, int l, const uint8_t **oid, int *oid_len) {
    int off=0; uint8_t tag; const uint8_t *ov; int ol;
    if (der_tlv(v,l,&off,&tag,&ov,&ol)!=0 || tag!=0x06) return -1;
    *oid=ov; *oid_len=ol; return 0;
}
static int parse_spki(const uint8_t *v, int l, X509 *x, char *err, int errcap) {
    int off=0; uint8_t tag; const uint8_t *av; int al;
    if (der_tlv(v,l,&off,&tag,&av,&al)!=0 || tag!=0x30) { if(err)memcpy(err,"证书公钥结构错误",22); return -1; }
    int aoff=0; uint8_t t2; const uint8_t *oidp; int oidl; const uint8_t *param=0; int pl=0;
    if (der_tlv(av,al,&aoff,&t2,&oidp,&oidl)!=0 || t2!=0x06) return -1;
    if (aoff<al) { if (der_tlv(av,al,&aoff,&t2,&param,&pl)!=0) return -1; }
    const uint8_t *bs; int bsl;
    if (der_tlv(v,l,&off,&tag,&bs,&bsl)!=0 || tag!=0x03 || bsl<2) return -1;
    if (bs[0]!=0) return -1;
    const uint8_t *kb=bs+1; int kl=bsl-1;
    if (oid_eq(oidp,oidl,OID_RSA,(int)sizeof(OID_RSA))) {
        x->pub_kind=2;
        int ro=0; uint8_t rt; const uint8_t *rv; int rl;
        if (der_tlv(kb,kl,&ro,&rt,&rv,&rl)!=0 || rt!=0x30) return -1;
        int ioff=0; const uint8_t *nv; int nl;
        if (der_tlv(rv,rl,&ioff,&rt,&nv,&nl)!=0 || rt!=0x02) return -1;
        while (nl>0 && *nv==0) { nv++; nl--; }
        x->rn=nv; x->rnlen=nl;
        if (der_tlv(rv,rl,&ioff,&rt,&nv,&nl)!=0 || rt!=0x02) return -1;
        while (nl>0 && *nv==0) { nv++; nl--; }
        x->re=nv; x->relen=nl;
        return 0;
    } else if (oid_eq(oidp,oidl,OID_EC,(int)sizeof(OID_EC))) {
        x->pub_kind=1;
        if (!param) return -1;
        if (oid_eq(param,pl,OID_P256,(int)sizeof(OID_P256))) x->curve=0;
        else if (oid_eq(param,pl,OID_P384,(int)sizeof(OID_P384))) x->curve=1;
        else { if (err) snprintf(err,(size_t)errcap,"不支持的 EC 曲线"); return -1; }
        int ql=(x->curve==0?64:96);
        if (kl != ql+1 || kb[0]!=0x04) return -1;
        x->qx=kb+1; x->qxlen=ql/2; x->qy=kb+1+ql/2; x->qylen=ql/2;
        return 0;
    }
    if (err) snprintf(err,(size_t)errcap,"不支持的证书公钥算法");
    return -1;
}
static int parse_extensions(const uint8_t *v, int l, X509 *x) {
    int off=0; uint8_t tag; const uint8_t *seq; int sl;
    if (der_tlv(v,l,&off,&tag,&seq,&sl)!=0 || tag!=0x30) return -1;
    int eoff=0;
    while (eoff<sl) {
        uint8_t et; const uint8_t *ev; int el;
        if (der_tlv(seq,sl,&eoff,&et,&ev,&el)!=0 || et!=0x30) break;
        int io=0; uint8_t t; const uint8_t *oid; int ol;
        if (der_tlv(ev,el,&io,&t,&oid,&ol)!=0 || t!=0x06) continue;
        int crit=0;
        if (io<el) { const uint8_t *cv; int cl; int save=io; if (der_tlv(ev,el,&io,&t,&cv,&cl)==0) { if (t==0x01) crit=cv[0]!=0; else io=save; } }
        const uint8_t *ov; int ol2;
        if (io>=el || der_tlv(ev,el,&io,&t,&ov,&ol2)!=0 || t!=0x04) continue;
        if (oid_eq(oid,ol,OID_BASIC,(int)sizeof(OID_BASIC))) {
            int bo=0; uint8_t bt; const uint8_t *bs; int bl;
            if (der_tlv(ov,ol2,&bo,&bt,&bs,&bl)==0 && bt==0x30) {
                x->is_ca=0; int so=0;
                if (so<bl) { uint8_t ft; const uint8_t *fv; int fl; if (der_tlv(bs,bl,&so,&ft,&fv,&fl)==0 && ft==0x01) x->is_ca = fv[0]!=0; }
            }
        } else if (oid_eq(oid,ol,OID_KU,(int)sizeof(OID_KU))) {
            int bo=0; uint8_t bt; const uint8_t *bs; int bl;
            if (der_tlv(ov,ol2,&bo,&bt,&bs,&bl)==0 && bt==0x03 && bl>=2) x->key_cert_sign = (bs[1] & 0x04)!=0;
        } else if (oid_eq(oid,ol,OID_SAN,(int)sizeof(OID_SAN))) {
            x->san=ov; x->san_len=ol2;
        }
        (void)crit;
    }
    return 0;
}
static int parse_name_cn(const uint8_t *name, int nlen, const uint8_t **cn, int *cn_len) {
    int off=0;
    while (off<nlen) {
        uint8_t t; const uint8_t *set; int sl;
        if (der_tlv(name,nlen,&off,&t,&set,&sl)!=0 || t!=0x31) break;
        int so=0;
        while (so<sl) {
            uint8_t t2; const uint8_t *seq; int ql;
            if (der_tlv(set,sl,&so,&t2,&seq,&ql)!=0 || t2!=0x30) break;
            int qo=0; const uint8_t *oid; int ol;
            if (der_tlv(seq,ql,&qo,&t2,&oid,&ol)!=0 || t2!=0x06) continue;
            uint8_t vt; const uint8_t *vv; int vl;
            if (der_tlv(seq,ql,&qo,&vt,&vv,&vl)!=0) continue;
            if (oid_eq(oid,ol,OID_CN,(int)sizeof(OID_CN))) { *cn=vv; *cn_len=vl; return 0; }
        }
    }
    return -1;
}
static int parse_x509(const uint8_t *der, int der_len, X509 *x, char *err, int errcap) {
    memset(x,0,sizeof(*x)); x->der=der; x->der_len=der_len;
    int off=0; uint8_t tag; const uint8_t *cert; int cl;
    if (der_tlv(der,der_len,&off,&tag,&cert,&cl)!=0 || tag!=0x30) return -1;
    int co=0;
    const uint8_t *tbs; int tbsl;
    int tbs_start=co;
    if (der_tlv(cert,cl,&co,&tag,&tbs,&tbsl)!=0 || tag!=0x30) return -1;
    x->tbs=cert+tbs_start; x->tbs_len=co-tbs_start;
    const uint8_t *alg; int algl;
    if (der_tlv(cert,cl,&co,&tag,&alg,&algl)!=0 || tag!=0x30) return -1;
    const uint8_t *soid; int soidl;
    if (parse_alg(alg,algl,&soid,&soidl)!=0) return -1;
    if (oid_eq(soid,soidl,OID_ECDSA_SHA256,(int)sizeof(OID_ECDSA_SHA256))) x->sig_kind=1;
    else if (oid_eq(soid,soidl,OID_ECDSA_SHA384,(int)sizeof(OID_ECDSA_SHA384))) x->sig_kind=2;
    else if (oid_eq(soid,soidl,OID_RSA_SHA256,(int)sizeof(OID_RSA_SHA256))) x->sig_kind=3;
    else if (oid_eq(soid,soidl,OID_RSA_SHA384,(int)sizeof(OID_RSA_SHA384))) x->sig_kind=4;
    else { if(err)snprintf(err,(size_t)errcap,"不支持的证书签名算法"); return -1; }
    const uint8_t *sigb; int sigbl;
    if (der_tlv(cert,cl,&co,&tag,&sigb,&sigbl)!=0 || tag!=0x03 || sigbl<2 || sigb[0]!=0) return -1;
    x->sig=sigb+1; x->sig_len=sigbl-1;
    int to=0;
    if (to<tbsl && tbs[to]==0xA0) { uint8_t vt; const uint8_t *vv; int vl; if (der_tlv(tbs,tbsl,&to,&vt,&vv,&vl)!=0) return -1; }
    for (int i=0;i<2;i++) { uint8_t vt; const uint8_t *vv; int vl; if (der_tlv(tbs,tbsl,&to,&vt,&vv,&vl)!=0) return -1; } /* serial, sigalg */
    /* issuer */
    { int st=to; const uint8_t *iv; int il; if (der_tlv(tbs,tbsl,&to,&tag,&iv,&il)!=0 || tag!=0x30) return -1; x->issuer=tbs+st; x->issuer_len=to-st; }
    /* validity */
    { const uint8_t *val; int vall; if (der_tlv(tbs,tbsl,&to,&tag,&val,&vall)!=0 || tag!=0x30) return -1;
      int vo=0; uint8_t t1,t2; const uint8_t *v1,*v2; int l1,l2;
      if (der_tlv(val,vall,&vo,&t1,&v1,&l1)!=0 || der_tlv(val,vall,&vo,&t2,&v2,&l2)!=0) return -1;
      if (parse_cert_time(v1,l1,&x->not_before)!=0 || parse_cert_time(v2,l2,&x->not_after)!=0) return -1; }
    /* subject */
    { int st=to; const uint8_t *sv; int sl; if (der_tlv(tbs,tbsl,&to,&tag,&sv,&sl)!=0 || tag!=0x30) return -1; x->subject=tbs+st; x->subject_len=to-st; parse_name_cn(x->subject,x->subject_len,&x->cn,&x->cn_len); }
    /* SPKI */
    { const uint8_t *sp; int spl; if (der_tlv(tbs,tbsl,&to,&tag,&sp,&spl)!=0 || tag!=0x30) return -1; if (parse_spki(sp,spl,x,err,errcap)!=0) return -1; }
    /* extensions */
    while (to<tbsl) {
        const uint8_t *ev; int el; uint8_t et;
        if (der_tlv(tbs,tbsl,&to,&et,&ev,&el)!=0) break;
        if (et==0xA3) parse_extensions(ev,el,x);
    }
    if (x->not_before==0 || x->not_after==0) return -1;
    return 0;
}
static int cert_sig_ok(const X509 *cert, const X509 *issuer) {
    if (cert->sig_kind==1 || cert->sig_kind==2) {
        if (issuer->pub_kind!=1) return -1;
        if (cert->sig_kind==1 && issuer->curve!=0) return -1;
        if (cert->sig_kind==2 && issuer->curve!=1) return -1;
        uint8_t h[48]; int hl;
        if (cert->sig_kind==1) { sha256_buf(cert->tbs,(size_t)cert->tbs_len,h); hl=32; }
        else { sha384_buf(cert->tbs,(size_t)cert->tbs_len,h); hl=48; }
        return ecdsa_verify(issuer->curve,issuer->qx,issuer->qxlen,issuer->qy,issuer->qylen,h,hl,cert->sig,cert->sig_len);
    } else {
        if (issuer->pub_kind!=2) return -1;
        uint8_t h[48]; int hl; int hid;
        if (cert->sig_kind==3) { sha256_buf(cert->tbs,(size_t)cert->tbs_len,h); hl=32; hid=256; }
        else { sha384_buf(cert->tbs,(size_t)cert->tbs_len,h); hl=48; hid=384; }
        return rsa_verify(issuer->rn,issuer->rnlen,issuer->re,issuer->relen,cert->sig,cert->sig_len,hid,h,hl);
    }
}
static int ci_eq(const uint8_t *a, int al, const char *b, int bl) {
    if (al!=bl) return 0;
    for (int i=0;i<al;i++) { char x=(char)a[i], y=b[i]; if(x>='A'&&x<='Z')x=(char)(x+32); if(y>='A'&&y<='Z')y=(char)(y+32); if(x!=y) return 0; }
    return 1;
}
static int host_match(const char *pattern, int plen, const char *host) {
    int hlen=(int)strlen(host);
    while (plen>0 && pattern[plen-1]=='.') plen--;
    while (hlen>0 && host[hlen-1]=='.') hlen--;
    if (plen>2 && pattern[0]=='*' && pattern[1]=='.') {
        const char *suf=(const char*)pattern+1; int sl=plen-1;
        if (hlen<=sl) return 0;
        if (!ci_eq((const uint8_t*)host+hlen-sl,sl,suf,sl)) return 0;
        int prefix=hlen-sl;
        if (prefix<1) return 0;
        for (int i=0;i<prefix;i++) if (host[i]=='.') return 0;
        return 1;
    }
    return ci_eq((const uint8_t*)host,hlen,pattern,plen);
}
static int cert_host_ok(const X509 *leaf, const char *host) {
    if (leaf->san && leaf->san_len>0) {
        int off=0; uint8_t tag; const uint8_t *seq; int sl;
        if (der_tlv(leaf->san,leaf->san_len,&off,&tag,&seq,&sl)==0 && tag==0x30) {
            int so=0; int matched=0;
            while (so<sl) {
                uint8_t gt; const uint8_t *gv; int gl;
                if (der_tlv(seq,sl,&so,&gt,&gv,&gl)!=0) break;
                if (gt==0x82 && host_match((const char*)gv,gl,host)) matched=1;
            }
            return matched;
        }
    }
    if (leaf->cn && leaf->cn_len>0) return host_match((const char*)leaf->cn,leaf->cn_len,host);
    return 0;
}
static void xerr(char *err, int cap, const char *msg) {
    if (err && cap>0) { strncpy(err,msg,(size_t)(cap-1)); err[cap-1]=0; }
}
/* 输入 TLS Certificate 消息体 mb/ml（3 字节总长 + 每证书 3 字节长 + DER） */
int WJZKernel_x509_verify(const uint8_t *mb, int ml, const char *host, char *err, int errcap) {
    if (err && errcap>0) err[0]=0;
    if (ml<3) { xerr(err,errcap,"证书消息为空"); return -1; }
    int total=(mb[0]<<16)|(mb[1]<<8)|mb[2];
    if (total<3 || total>ml-3) { xerr(err,errcap,"证书消息长度错误"); return -1; }
    X509 chain[8]; int n=0;
    int off=3;
    while (off+3 <= 3+total && n<8) {
        int l=(mb[off]<<16)|(mb[off+1]<<8)|mb[off+2]; off+=3;
        if (l<=0 || off+l>ml) { xerr(err,errcap,"证书 DER 越界"); return -1; }
        if (parse_x509(mb+off,l,&chain[n],err,errcap)!=0) { if(!err[0]) xerr(err,errcap,"证书解析失败"); return -1; }
        off+=l; n++;
    }
    if (n==0) { xerr(err,errcap,"服务器未提供证书"); return -1; }
    int64_t now=now_sec();
    for (int i=0;i<n;i++) {
        if (now < chain[i].not_before) { xerr(err,errcap,"证书尚未生效"); return -1; }
        if (now > chain[i].not_after) { xerr(err,errcap,"证书已过期"); return -1; }
        if (i>0 && !chain[i].is_ca) { xerr(err,errcap,"中间证书不是 CA"); return -1; }
    }
    if (!cert_host_ok(&chain[0],host)) { xerr(err,errcap,"证书主机名不匹配"); return -1; }
    /* 逐级验证链上签名；任意一级若直接由内置信任根签发即验证成功，
     * 允许服务器额外附带交叉签名证书（如 example.com 发送的 4 级链）。 */
    int sigbad=0;
    for (int j=0;j<n;j++) {
        if (j>0) {
            if (!chain[j].is_ca) { xerr(err,errcap,"中间证书不是 CA"); return -1; }
            if (chain[j-1].issuer_len != chain[j].subject_len ||
                memcmp(chain[j-1].issuer,chain[j].subject,(size_t)chain[j-1].issuer_len)!=0) {
                xerr(err,errcap,"证书链签发者不匹配"); return -1;
            }
            if (cert_sig_ok(&chain[j-1],&chain[j])!=0) { xerr(err,errcap,"证书签名校验失败"); return -1; }
        }
        /* 本身是内置根（DER 完全一致） */
        for (int r=0;r<g_x509_root_count;r++) {
            if (g_x509_roots[r].len==chain[j].der_len &&
                memcmp(g_x509_roots[r].der,chain[j].der,(size_t)chain[j].der_len)==0) return 0;
        }
        /* 由内置根签发 */
        for (int r=0;r<g_x509_root_count;r++) {
            X509 root; char rerr[64]; rerr[0]=0;
            if (parse_x509(g_x509_roots[r].der,g_x509_roots[r].len,&root,rerr,(int)sizeof(rerr))!=0) continue;
            if (!root.is_ca) continue;
            if (chain[j].issuer_len != root.subject_len ||
                memcmp(chain[j].issuer,root.subject,(size_t)chain[j].issuer_len)!=0) continue;
            if (cert_sig_ok(&chain[j],&root)==0) return 0;
            sigbad=1;
        }
    }
    xerr(err,errcap, sigbad ? "证书链根签名不受信任" : "证书链签发者不受信任");
    return -1;
}


/* TLS 1.3 Certificate 消息: context_len(1)=0, list_len(3), [cert_len(3), DER, ext_len(2), ext]...
 * 转换为 TLS 1.2 风格 (total3 + entries len3+DER) 后复用 WJZKernel_x509_verify。 */
int WJZKernel_x509_verify13(const uint8_t *mb, int ml, const char *host, char *err, int errcap) {
    if (err && errcap > 0) err[0] = 0;
    if (ml < 4) { xerr(err, errcap, "证书消息为空"); return -1; }
    int ctx = mb[0];
    if (ctx != 0 || 1 + ctx + 3 > ml) { xerr(err, errcap, "证书请求上下文错误"); return -1; }
    int total = (mb[1 + ctx] << 16) | (mb[2 + ctx] << 8) | mb[3 + ctx];
    int off = 4 + ctx, end = off + total;
    if (end > ml) { xerr(err, errcap, "证书消息长度错误"); return -1; }
    static uint8_t conv[32768]; int o = 3;
    while (off + 3 <= end) {
        int l = (mb[off] << 16) | (mb[off+1] << 8) | mb[off+2]; off += 3;
        if (l <= 0 || off + l + 2 > end) { xerr(err, errcap, "证书 DER 越界"); return -1; }
        if (o + 3 + l > (int)sizeof(conv)) { xerr(err, errcap, "证书链过大"); return -1; }
        conv[o++] = (uint8_t)(l >> 16); conv[o++] = (uint8_t)(l >> 8); conv[o++] = (uint8_t)l;
        memcpy(conv + o, mb + off, (size_t)l); o += l;
        int el = (mb[off + l] << 8) | mb[off + l + 1];
        off += l + 2 + el;
    }
    conv[0] = (uint8_t)((o - 3) >> 16); conv[1] = (uint8_t)((o - 3) >> 8); conv[2] = (uint8_t)(o - 3);
    return WJZKernel_x509_verify(conv, o, host, err, errcap);
}

/* TLS 1.3 CertificateVerify 验签: 用证书消息中的叶证书公钥验证 32 字节 transcript hash。
 * scheme: 0x0804 rsa_pss_rsae_sha256, 0x0403 ecdsa_secp256r1_sha256, 0x0401 rsa_pkcs1_sha256(容错)。 */
int WJZKernel_x509_cv_verify(const uint8_t *certmsg, int cml, int scheme,
                             const uint8_t *sig, int siglen, const uint8_t hash[32],
                             char *err, int errcap) {
    if (err && errcap > 0) err[0] = 0;
    if (cml < 4 || certmsg[0] != 0) { xerr(err, errcap, "证书消息格式错误"); return -1; }
    int off = 4;
    if (off + 3 > cml) { xerr(err, errcap, "证书消息为空"); return -1; }
    int cl = (certmsg[off] << 16) | (certmsg[off+1] << 8) | certmsg[off+2]; off += 3;
    if (cl <= 0 || off + cl > cml) { xerr(err, errcap, "叶证书越界"); return -1; }
    X509 leaf; char perr[64]; perr[0] = 0;
    if (parse_x509(certmsg + off, cl, &leaf, perr, (int)sizeof(perr)) != 0) {
        xerr(err, errcap, "叶证书解析失败"); return -1;
    }
    if (scheme == 0x0403) {
        if (leaf.pub_kind != 1 || leaf.curve != 0) { xerr(err, errcap, "签名算法与叶证书公钥不匹配"); return -1; }
        if (ecdsa_verify(0, leaf.qx, leaf.qxlen, leaf.qy, leaf.qylen, hash, 32, sig, siglen) != 0) {
            xerr(err, errcap, "CertificateVerify ECDSA 验签失败"); return -1;
        }
        return 0;
    } else if (scheme == 0x0804) {
        if (leaf.pub_kind != 2) { xerr(err, errcap, "签名算法与叶证书公钥不匹配"); return -1; }
        if (rsa_pss_verify(leaf.rn, leaf.rnlen, leaf.re, leaf.relen, sig, siglen, hash, 32) != 0) {
            xerr(err, errcap, "CertificateVerify RSA-PSS 验签失败"); return -1;
        }
        return 0;
    } else if (scheme == 0x0401) {
        if (leaf.pub_kind != 2) { xerr(err, errcap, "签名算法与叶证书公钥不匹配"); return -1; }
        if (rsa_verify(leaf.rn, leaf.rnlen, leaf.re, leaf.relen, sig, siglen, 256, hash, 32) != 0) {
            xerr(err, errcap, "CertificateVerify RSA 验签失败"); return -1;
        }
        return 0;
    }
    xerr(err, errcap, "不支持的 CertificateVerify 签名算法");
    return -1;
}

/* P-256 ECDH: peer64 = X||Y (各 32 字节大端)，输出 32 字节共享秘密 x 坐标。
 * 复用 X.509 验签里的 P-256 域运算，供 TLS1.2 在服务器选择 secp256r1 时使用。 */
int WJZKernel_p256_ecdh(const uint8_t *priv, const uint8_t *peer64, uint8_t *out32) {
    Curve c; if (curve_init(&c, 0) != 0) return -1;
    Big d, X, Y; bfrom_bytes(&d, priv, 32);
    bfrom_bytes(&X, peer64, 32); bfrom_bytes(&Y, peer64 + 32, 32);
    if (!d.n || bcm(&d, &c.n) >= 0) return -1;
    if (bcm(&X, &c.p) >= 0 || bcm(&Y, &c.p) >= 0) return -1;
    Big y2, x2, x3, ax, rhs, tmp, a;
    fp_sqr(&c, &Y, &y2); fp_sqr(&c, &X, &x2); fp_mul(&c, &x2, &X, &x3);
    curve_a(&c, &a); fp_mul(&c, &a, &X, &ax); fp_add(&c, &ax, &c.b, &tmp); fp_add(&c, &x3, &tmp, &rhs);
    if (bcm(&y2, &rhs) != 0) return -1;
    JP R; ec_mul_affine(&c, &d, &X, &Y, &R);
    if (R.inf) return -1;
    Big rx; ec_to_affine_x(&c, &R, &rx);
    bto_bytes(&rx, out32, 32);
    return 0;
}

/* 由 32 字节私钥生成 P-256 未压缩点（不含 0x04 前缀，X||Y 各 32 字节）。 */
int WJZKernel_p256_pubkey(const uint8_t *priv, uint8_t *pub64) {
    Curve c; if (curve_init(&c, 0) != 0) return -1;
    Big d; bfrom_bytes(&d, priv, 32);
    if (!d.n || bcm(&d, &c.n) >= 0) return -1;
    JP R; ec_mul_affine(&c, &d, &c.gx, &c.gy, &R);
    if (R.inf) return -1;
    Big zi, zi2, zi3, rx, ry;
    fp_inv(&c, &R.Z, &zi); fp_sqr(&c, &zi, &zi2); fp_mul(&c, &zi2, &zi, &zi3);
    fp_mul(&c, &R.X, &zi2, &rx); fp_mul(&c, &R.Y, &zi3, &ry);
    bto_bytes(&rx, pub64, 32); bto_bytes(&ry, pub64 + 32, 32);
    return 0;
}
