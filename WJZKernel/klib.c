/*
 * klib.c — WJZKernel freestanding libc 子集
 *
 * 内核以 -ffreestanding -nostdlib 链接，没有 libc。
 * GCC 在优化时仍会对结构体赋值/大块拷贝生成 memcpy/memset 调用，
 * 这里必须提供这些符号，否则 ld 阶段报 undefined reference。
 *
 * 不 include <string.h>/<stdio.h>，避免与 glibc 原型的 restrict 限定词冲突；
 * 原型统一由 WJZKernel.h 声明。
 */

#include <stdarg.h>
#include <stdint.h>
#include <stddef.h>

/* ═══════════════════════════════════════════════════════════════
 *  内存 / 字符串
 * ═══════════════════════════════════════════════════════════════ */

void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d == s || n == 0) return dst;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    while (n--) *d++ = (unsigned char)c;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (; n--; x++, y++) {
        if (*x != *y) return (int)*x - (int)*y;
    }
    return 0;
}

size_t strlen(const char *s) {
    const char *p = s;
    while (*p) p++;
    return (size_t)(p - s);
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    if (n == 0) return 0;
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

char *strncpy(char *dst, const char *src, size_t n) {
    char *d = dst;
    while (n && (*d++ = *src++) != '\0') n--;
    while (n--) *d++ = '\0';
    return dst;
}

char *strcpy(char *dst, const char *src) {
    char *d = dst;
    while ((*d++ = *src++) != '\0');
    return dst;
}

char *strchr(const char *s, int c) {
    char ch = (char)c;
    for (;; s++) {
        if (*s == ch) return (char *)s;
        if (!*s) return NULL;
    }
}

char *strrchr(const char *s, int c) {
    char ch = (char)c;
    const char *last = NULL;
    for (;; s++) {
        if (*s == ch) last = s;
        if (!*s) break;
    }
    return (char *)last;
}

int atoi(const char *s) {
    int sign = 1, v = 0;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') { s++; }
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v * sign;
}

/* "0.1.8" 这种点分版本号比较: a < b 返回负数, 相等 0, 大返回正数。
 * 不能拿 strcmp 比 —— "0.1.10" 按字典序反而小于 "0.1.9"。
 * 缺的段按 0 算 ("0.1" == "0.1.0"); 非数字段就地截断。 */
int WJZKernel_version_cmp(const char *a, const char *b) {
    if (!a) a = "";
    if (!b) b = "";
    while (*a || *b) {
        int va = 0, vb = 0;
        while (*a >= '0' && *a <= '9') { va = va * 10 + (*a - '0'); a++; }
        while (*b >= '0' && *b <= '9') { vb = vb * 10 + (*b - '0'); b++; }
        if (va != vb) return va - vb;
        if (*a == '.') a++;
        if (*b == '.') b++;
        /* 兜底: 吃掉不认识的字符, 否则两边都停住会死循环 */
        while (*a && *a != '.' && !(*a >= '0' && *a <= '9')) a++;
        while (*b && *b != '.' && !(*b >= '0' && *b <= '9')) b++;
        if (!*a && !*b) break;
    }
    return 0;
}

/* ═══════════════════════════════════════════════════════════════
 *  snprintf — 支持 %d %i %u %o %x %X %c %s %p %%，
 *  标志 -+ 0 # ，宽度（数字或 *），精度（.数字 或 .*），
 *  长度修饰 hh h l ll z t j
 * ═══════════════════════════════════════════════════════════════ */

typedef struct {
    char  *buf;    /* NULL 或 cap==0 时只计数 */
    size_t cap;    /* 含结尾 NUL 的缓冲区大小 */
    size_t len;    /* 实际会写出的字符数（不含 NUL），可超过 cap */
} fmt_out_t;

static void fmt_putc(fmt_out_t *o, char c) {
    if (o->buf && o->cap && o->len + 1 < o->cap) o->buf[o->len] = c;
    o->len++;
}

static void fmt_puts(fmt_out_t *o, const char *s, size_t n) {
    while (n--) fmt_putc(o, *s++);
}

static void fmt_pad(fmt_out_t *o, char c, int n) {
    while (n-- > 0) fmt_putc(o, c);
}

static void fmt_num(fmt_out_t *o, uint64_t v, unsigned base, int upper,
                    const char *prefix, int width, int prec,
                    int left, int zero)
{
    char tmp[24];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;

    /* 精度为 0 且值为 0 → 不输出任何数字 */
    if (!(v == 0 && prec == 0)) {
        if (v == 0) tmp[n++] = '0';
        else while (v) { tmp[n++] = digits[v % base]; v /= base; }
    }

    int plen = (int)strlen(prefix);
    int prec_zeros = (prec > n) ? prec - n : 0;
    int total = plen + prec_zeros + n;
    int pad = (width > total) ? width - total : 0;

    /* '0' 标志在指定精度时失效 (C11 7.21.6.1p6) */
    if (zero && prec >= 0) zero = 0;

    if (!left && !zero) fmt_pad(o, ' ', pad);
    fmt_puts(o, prefix, (size_t)plen);
    if (!left && zero) { fmt_pad(o, '0', pad); pad = 0; }
    fmt_pad(o, '0', prec_zeros);
    while (n--) fmt_putc(o, tmp[n]);
    if (left) fmt_pad(o, ' ', pad);
}

static void fmt_str(fmt_out_t *o, const char *s, int width, int prec, int left) {
    if (!s) s = "(null)";
    size_t n = strlen(s);
    if (prec >= 0 && (size_t)prec < n) n = (size_t)prec;
    int pad = (width > (int)n) ? width - (int)n : 0;
    if (!left) fmt_pad(o, ' ', pad);
    fmt_puts(o, s, n);
    if (left) fmt_pad(o, ' ', pad);
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    fmt_out_t o = { buf, size, 0 };

    for (const char *p = fmt; *p; p++) {
        if (*p != '%') { fmt_putc(&o, *p); continue; }

        p++;
        if (*p == '%') { fmt_putc(&o, '%'); continue; }
        if (!*p) break;

        int left = 0, zero = 0, plus = 0, space = 0, sharp = 0;
        for (;; p++) {
            if (*p == '-')      left  = 1;
            else if (*p == '0') zero  = 1;
            else if (*p == '+') plus  = 1;
            else if (*p == ' ') space = 1;
            else if (*p == '#') sharp = 1;
            else break;
        }

        int width = 0;
        if (*p == '*') { width = va_arg(ap, int); p++; if (width < 0) { left = 1; width = -width; } }
        else while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); p++; }

        int prec = -1;
        if (*p == '.') {
            p++;
            prec = 0;
            if (*p == '*') { prec = va_arg(ap, int); p++; if (prec < 0) prec = -1; }
            else while (*p >= '0' && *p <= '9') { prec = prec * 10 + (*p - '0'); p++; }
        }

        int ll = 0;
        if (*p == 'h') { p++; if (*p == 'h') { p++; } }
        else if (*p == 'l') { p++; if (*p == 'l') { ll = 2; p++; } }
        else if (*p == 'z') { p++; ll = 2; }
        else if (*p == 't') { p++; ll = 2; }
        else if (*p == 'j') { p++; ll = 2; }

        char conv = *p;
        if (!conv) break;

        switch (conv) {
        case 'd': case 'i': {
            int64_t sv = ll ? va_arg(ap, int64_t)
                            : (int64_t)va_arg(ap, int);
            uint64_t uv;
            const char *pre;
            if (sv < 0) { uv = (uint64_t)(-(sv + 1)) + 1; pre = "-"; }
            else { uv = (uint64_t)sv; pre = plus ? "+" : (space ? " " : ""); }
            fmt_num(&o, uv, 10, 0, pre, width, prec, left, zero);
            break;
        }
        case 'u': case 'o': case 'x': case 'X': {
            uint64_t uv = ll ? va_arg(ap, uint64_t)
                             : (uint64_t)va_arg(ap, unsigned);
            unsigned base = (conv == 'o') ? 8 : ((conv == 'u') ? 10 : 16);
            char pfx[3]; int pl = 0;
            if (sharp && base == 16 && uv) { pfx[pl++] = '0'; pfx[pl++] = (conv == 'X') ? 'X' : 'x'; }
            else if (sharp && base == 8) { pfx[pl++] = '0'; }
            pfx[pl] = '\0';
            fmt_num(&o, uv, base, conv == 'X', pfx, width, prec, left, zero);
            break;
        }
        case 'p': {
            uintptr_t uv = (uintptr_t)va_arg(ap, void *);
            fmt_num(&o, (uint64_t)uv, 16, 0, "0x", width, prec, left, zero);
            break;
        }
        case 'c': {
            char c = (char)va_arg(ap, int);
            if (!left) fmt_pad(&o, ' ', width > 1 ? width - 1 : 0);
            fmt_putc(&o, c);
            if (left) fmt_pad(&o, ' ', width > 1 ? width - 1 : 0);
            break;
        }
        case 's': {
            fmt_str(&o, va_arg(ap, const char *), width, prec, left);
            break;
        }
        default:
            fmt_putc(&o, '%');
            fmt_putc(&o, conv);
            break;
        }
    }

    if (buf && size) buf[(o.len < size - 1) ? o.len : size - 1] = '\0';
    return (int)o.len;
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return r;
}
