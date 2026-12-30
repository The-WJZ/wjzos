/* mini_libc.c —— 用户态 GUI 应用的最小编译器支撑库（无堆、无 stdio） */
#include <stddef.h>
#include <stdint.h>

void *memset(void *d, int c, size_t n) {
    unsigned char *p = (unsigned char *)d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}
void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    while (n--) *dd++ = *ss++;
    return d;
}
void *memmove(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    if (dd < ss) { while (n--) *dd++ = *ss++; }
    else { dd += n; ss += n; while (n--) *--dd = *--ss; }
    return d;
}
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    while (n--) { if (*x != *y) return (int)*x - (int)*y; x++; y++; }
    return 0;
}
void *memchr(const void *s, int c, size_t n) {
    const unsigned char *p = (const unsigned char *)s;
    while (n--) { if (*p == (unsigned char)c) return (void *)p; p++; }
    return 0;
}
size_t strlen(const char *s) { size_t n = 0; while (s && s[n]) n++; return n; }
size_t strnlen(const char *s, size_t max) { size_t n = 0; while (s && n < max && s[n]) n++; return n; }
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    if (!n) return 0;
    return (unsigned char)*a - (unsigned char)*b;
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
char *strncpy(char *d, const char *s, size_t n) {
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
char *strcat(char *d, const char *s) { char *r = d; while (*d) d++; while ((*d++ = *s++)) {} return r; }
char *strncat(char *d, const char *s, size_t n) {
    char *r = d; while (*d) d++;
    while (n-- && *s) *d++ = *s++;
    *d = 0; return r;
}
char *strchr(const char *s, int c) {
    while (*s) { if (*s == (char)c) return (char *)s; s++; }
    return c == 0 ? (char *)s : 0;
}
char *strrchr(const char *s, int c) {
    const char *last = 0;
    while (*s) { if (*s == (char)c) last = s; s++; }
    return c == 0 ? (char *)s : (char *)last;
}
char *strstr(const char *h, const char *n) {
    if (!*n) return (char *)h;
    for (; *h; h++) {
        const char *a = h, *b = n;
        while (*a && *b && *a == *b) { a++; b++; }
        if (!*b) return (char *)h;
    }
    return 0;
}
int atoi(const char *s) {
    int neg = 0, v = 0;
    while (*s == ' ' || *s == '\t' || *s == '\n') s++;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return neg ? -v : v;
}
/* 极简 vsnprintf：支持 %d/%u/%ld/%lu/%x/%X/%s/%c/%p/%% 与宽度/零填充/负号/精度(.Ns) */
int mini_vsnprintf(char *out, size_t cap, const char *fmt, __builtin_va_list ap) {
    size_t o = 0;
#define PUT(ch) do { if (o + 1 < cap) out[o] = (char)(ch); o++; } while (0)
    for (; *fmt; fmt++) {
        if (*fmt != '%') { PUT(*fmt); continue; }
        fmt++;
        int left = 0, zero = 0, plus = 0;
        for (;;) {
            if (*fmt == '-') { left = 1; fmt++; }
            else if (*fmt == '0') { zero = 1; fmt++; }
            else if (*fmt == '+') { plus = 1; fmt++; }
            else break;
        }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
        int prec = -1;
        if (*fmt == '.') { fmt++; prec = 0; while (*fmt >= '0' && *fmt <= '9') { prec = prec * 10 + (*fmt - '0'); fmt++; } }
        int lng = 0;
        while (*fmt == 'l' || *fmt == 'z') { lng++; fmt++; }
        char tmp[64]; int tn = 0;
        char spec = *fmt;
        if (spec == '%') { PUT('%'); continue; }
        if (spec == 's') {
            const char *s = __builtin_va_arg(ap, const char *);
            if (!s) s = "(null)";
            int len = 0; while (s[len] && (prec < 0 || len < prec)) len++;
            if (!left) for (int i = len; i < width; i++) PUT(' ');
            for (int i = 0; i < len; i++) PUT(s[i]);
            if (left) for (int i = len; i < width; i++) PUT(' ');
            continue;
        }
        if (spec == 'c') {
            char c = (char)__builtin_va_arg(ap, int);
            if (!left) for (int i = 1; i < width; i++) PUT(' ');
            PUT(c);
            if (left) for (int i = 1; i < width; i++) PUT(' ');
            continue;
        }
        unsigned long long u = 0; int neg = 0;
        if (spec == 'd' || spec == 'i') {
            long long v = lng ? __builtin_va_arg(ap, long long) : (long long)__builtin_va_arg(ap, int);
            if (v < 0) { neg = 1; u = (unsigned long long)(-(v + 1)) + 1; } else u = (unsigned long long)v;
        } else if (spec == 'u' || spec == 'x' || spec == 'X' || spec == 'p') {
            if (spec == 'p') u = (unsigned long long)(uintptr_t)__builtin_va_arg(ap, void *);
            else u = lng ? __builtin_va_arg(ap, unsigned long long) : (unsigned long long)__builtin_va_arg(ap, unsigned int);
            if (spec == 'p') { tmp[tn++] = '0'; tmp[tn++] = 'x'; }
        } else { PUT('%'); PUT(spec); continue; }
        unsigned base = (spec == 'x' || spec == 'X' || spec == 'p') ? 16 : 10;
        const char *dig = (spec == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
        char num[32]; int nn = 0;
        if (u == 0) num[nn++] = '0';
        while (u) { num[nn++] = dig[u % base]; u /= base; }
        if (neg) tmp[tn++] = '-'; else if (plus && (spec == 'd' || spec == 'i')) tmp[tn++] = '+';
        while (nn > 0) tmp[tn++] = num[--nn];
        int padn = width > tn ? width - tn : 0;
        if (!left && !zero) for (int i = 0; i < padn; i++) PUT(' ');
        if (!left && zero) {
            int k = 0;
            while (k < tn && (tmp[k] == '-' || tmp[k] == '+' || (k < 2 && tmp[k] == '0' && (tmp[k+1] == 'x' || tmp[k+1] == 'X')))) { PUT(tmp[k]); k++; }
            for (int i = 0; i < padn; i++) PUT('0');
            for (; k < tn; k++) PUT(tmp[k]);
        } else {
            for (int i = 0; i < tn; i++) PUT(tmp[i]);
        }
        if (left) for (int i = 0; i < padn; i++) PUT(' ');
    }
    if (cap > 0) out[o < cap ? o : cap - 1] = 0;
#undef PUT
    return (int)o;
}
int snprintf(char *out, size_t cap, const char *fmt, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int n = mini_vsnprintf(out, cap, fmt, ap);
    __builtin_va_end(ap);
    return n;
}
int vsnprintf(char *out, size_t cap, const char *fmt, __builtin_va_list ap) {
    return mini_vsnprintf(out, cap, fmt, ap);
}
/* 非商店应用的占位符号：store 应用会链接 512KB 的强定义覆盖它 */
__attribute__((weak)) unsigned char wjz_store_pkg[1];
