/*
 * libc/shim.c — 内核里给 libchewing 用的 libc 垫片
 *
 * 只实现 libchewing 真正调用的那一小撮函数:
 *   - 内存文件 (fopen/fread/fwrite/fscanf/fgets): 词库和拼音表是嵌入
 *     在内核里的只读数据, 用户词库文件则是一块堆缓冲 (关机即失)
 *   - 字符串 (strdup/strcat/strstr/strtok)
 *   - 排序/查找 (qsort/bsearch), 数字转换 (strtol/atol)
 *   - 其它系统调用一律返回失败
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>

#include "WJZKernel.h"

int errno = 0;

/* ── 嵌入数据表 ─────────────────────────────────────────────── */

extern const unsigned char WJZKernel_chewing_dict_dat[];
extern const unsigned char WJZKernel_chewing_dict_dat_end[];
extern const unsigned char WJZKernel_chewing_tree_dat[];
extern const unsigned char WJZKernel_chewing_tree_dat_end[];
extern const unsigned char WJZKernel_chewing_pinyin_tab[];
extern const unsigned char WJZKernel_chewing_pinyin_tab_end[];
extern const unsigned char WJZKernel_chewing_symbols_dat[];
extern const unsigned char WJZKernel_chewing_symbols_dat_end[];
extern const unsigned char WJZKernel_chewing_swkb_dat[];
extern const unsigned char WJZKernel_chewing_swkb_dat_end[];

typedef struct {
    const char *name;
    const unsigned char *start;
    const unsigned char *end;
} embed_entry_t;

static const embed_entry_t g_embed[] = {
    { "dictionary.dat", WJZKernel_chewing_dict_dat, WJZKernel_chewing_dict_dat_end },
    { "index_tree.dat", WJZKernel_chewing_tree_dat, WJZKernel_chewing_tree_dat_end },
    { "pinyin.tab",     WJZKernel_chewing_pinyin_tab, WJZKernel_chewing_pinyin_tab_end },
    { "symbols.dat",    WJZKernel_chewing_symbols_dat, WJZKernel_chewing_symbols_dat_end },
    { "swkb.dat",       WJZKernel_chewing_swkb_dat, WJZKernel_chewing_swkb_dat_end },
    { NULL, NULL, NULL }
};

const unsigned char *wjz_embed_lookup(const char *path, size_t *len) {
    if (!path) return NULL;
    const char *base = path;
    for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;

    for (int i = 0; g_embed[i].name; i++) {
        if (strcmp(g_embed[i].name, base) == 0) {
            if (len) *len = (size_t)(g_embed[i].end - g_embed[i].start);
            return g_embed[i].start;
        }
    }
    return NULL;
}

/* ── 内存文件 ───────────────────────────────────────────────── */

static FILE g_stdin_obj  = { 0, 0, 0, NULL, 0, 0, 0 };
static FILE g_stdout_obj = { 0, 0, 0, NULL, 0, 0, 0 };
static FILE g_stderr_obj = { 0, 0, 0, NULL, 0, 0, 0 };

FILE *stdin  = &g_stdin_obj;
FILE *stdout = &g_stdout_obj;
FILE *stderr = &g_stderr_obj;

FILE *fopen(const char *path, const char *mode) {
    if (!path || !mode) return NULL;

    int write_mode = (mode[0] == 'w' || mode[0] == 'a' || strchr(mode, '+'));

    if (write_mode) {
        FILE *f = calloc(1, sizeof(FILE));
        if (!f) return NULL;
        f->wcap = 65536;
        f->wbuf = malloc(f->wcap);
        if (!f->wbuf) { free(f); return NULL; }
        f->writable = 1;
        return f;
    }

    size_t len = 0;
    const unsigned char *p = wjz_embed_lookup(path, &len);
    if (!p) return NULL;

    FILE *f = calloc(1, sizeof(FILE));
    if (!f) return NULL;
    f->data = p;
    f->size = len;
    return f;
}

int fclose(FILE *f) {
    if (!f) return EOF;
    if (f == stdin || f == stdout || f == stderr) return 0;
    if (f->wbuf) free(f->wbuf);
    free(f);
    return 0;
}

static int file_getc(FILE *f) {
    if (!f) return EOF;
    unsigned char c;
    if (f->data) {
        if (f->pos >= f->size) { f->eof = 1; return EOF; }
        c = f->data[f->pos++];
    } else if (f->wbuf) {
        if (f->pos >= f->size) { f->eof = 1; return EOF; }
        c = f->wbuf[f->pos++];
    } else {
        return EOF;
    }
    return (int)c;
}

static int file_ungetc(FILE *f) {
    if (!f || f->pos == 0) return EOF;
    f->pos--;
    f->eof = 0;
    return 0;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *f) {
    if (!ptr || !f || size == 0 || nmemb == 0) return 0;
    unsigned char *out = ptr;
    size_t total = size * nmemb;
    size_t n = 0;
    while (n < total) {
        int c = file_getc(f);
        if (c == EOF) break;
        out[n++] = (unsigned char)c;
    }
    return n / size;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *f) {
    if (!ptr || !f || !f->writable || size == 0 || nmemb == 0) return 0;
    const unsigned char *in = ptr;
    size_t total = size * nmemb;
    size_t n = 0;
    while (n < total) {
        if (f->pos + 1 > f->wcap) break;
        if (f->pos == f->size) f->size++;
        f->wbuf[f->pos++] = in[n++];
    }
    return n / size;
}

int fgetc(FILE *f) { return file_getc(f); }
int fputc(int c, FILE *f) {
    unsigned char ch = (unsigned char)c;
    return fwrite(&ch, 1, 1, f) == 1 ? (int)ch : EOF;
}

char *fgets(char *s, int n, FILE *f) {
    if (!s || n <= 0 || !f) return NULL;
    int i = 0;
    while (i < n - 1) {
        int c = file_getc(f);
        if (c == EOF) break;
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    if (i == 0) return NULL;
    s[i] = '\0';
    return s;
}

int fflush(FILE *f) { (void)f; return 0; }

int fseek(FILE *f, long off, int whence) {
    if (!f) return -1;
    long base = 0;
    if (whence == SEEK_CUR) base = (long)f->pos;
    else if (whence == SEEK_END) base = (long)f->size;
    long np = base + off;
    if (np < 0) return -1;
    f->pos = (size_t)np;
    f->eof = 0;
    return 0;
}

long ftell(FILE *f) { return f ? (long)f->pos : -1; }

/* ── fscanf (只支持 %d %u %x %s %c 和 %h/%l 修饰) ───────────── */

static void scan_skip_ws(FILE *f) {
    for (;;) {
        int c = file_getc(f);
        if (c == EOF) return;
        if (!isspace(c)) { file_ungetc(f); return; }
    }
}

static int scan_int(FILE *f, int base, long *out) {
    scan_skip_ws(f);
    int neg = 0;
    int c = file_getc(f);
    if (c == '-' || c == '+') { neg = (c == '-'); c = file_getc(f); }
    if (c == EOF) return 0;

    int digits = 0, overflow = 0;
    long v = 0;
    while (c != EOF) {
        int d;
        if (base == 16) {
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else break;
        } else {
            if (c < '0' || c > '9') break;
            d = c - '0';
        }
        if (v > (0x7fffffffl - d) / base) overflow = 1;
        v = v * base + d;
        digits++;
        c = file_getc(f);
    }
    if (c != EOF) file_ungetc(f);
    if (!digits) return 0;
    (void)overflow;
    *out = neg ? -v : v;
    return 1;
}

int fscanf(FILE *f, const char *fmt, ...) {
    if (!f || !fmt) return EOF;

    va_list ap;
    va_start(ap, fmt);
    int assigned = 0;

    for (const char *p = fmt; *p; p++) {
        if (isspace((unsigned char)*p)) {
            scan_skip_ws(f);
            continue;
        }
        if (*p != '%') {
            int c = file_getc(f);
            if (c != (unsigned char)*p) { if (c != EOF) file_ungetc(f); break; }
            continue;
        }

        p++;
        int lmod = 0, hmod = 0;
        while (*p == 'l') { lmod++; p++; }
        while (*p == 'h') { hmod++; p++; }

        char conv = *p;
        if (!conv) break;

        if (conv == '%') {
            int c = file_getc(f);
            if (c != '%') { if (c != EOF) file_ungetc(f); break; }
            continue;
        }

        if (conv == 'c') {
            int c = file_getc(f);
            if (c == EOF) break;
            *(va_arg(ap, char *)) = (char)c;
            assigned++;
            continue;
        }

        if (conv == 's') {
            scan_skip_ws(f);
            char *out = va_arg(ap, char *);
            int n = 0;
            for (;;) {
                int c = file_getc(f);
                if (c == EOF) break;
                if (isspace(c)) { file_ungetc(f); break; }
                out[n++] = (char)c;
            }
            out[n] = '\0';
            if (n == 0) break;
            assigned++;
            continue;
        }

        if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'x' || conv == 'X') {
            int base = (conv == 'x' || conv == 'X') ? 16 : 10;
            long v;
            if (!scan_int(f, base, &v)) break;

            if (lmod) {
                if (conv == 'u' || conv == 'x' || conv == 'X')
                    *(va_arg(ap, unsigned long *)) = (unsigned long)v;
                else
                    *(va_arg(ap, long *)) = v;
            } else if (hmod == 2) {
                *(va_arg(ap, signed char *)) = (signed char)v;
            } else if (hmod == 1) {
                if (conv == 'u') *(va_arg(ap, unsigned short *)) = (unsigned short)v;
                else *(va_arg(ap, short *)) = (short)v;
            } else {
                if (conv == 'u' || conv == 'x' || conv == 'X')
                    *(va_arg(ap, unsigned int *)) = (unsigned int)v;
                else
                    *(va_arg(ap, int *)) = (int)v;
            }
            assigned++;
            continue;
        }

        /* 不认识的格式符: 放弃 */
        break;
    }

    va_end(ap);
    return assigned;
}

/* ── printf 家族 ────────────────────────────────────────────── */

int fputs(const char *s, FILE *f) {
    size_t n = strlen(s);
    return fwrite(s, 1, n, f) == n ? 0 : EOF;
}

int fprintf(FILE *f, const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fputs(buf, f ? f : stdout);
    return n;
}

int printf(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    for (int i = 0; buf[i]; i++) WJZKernel_console_putc(buf[i]);
    return n;
}

int sprintf(char *buf, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, (size_t)-1, fmt, ap);
    va_end(ap);
    return n;
}

/* ── 字符串 ─────────────────────────────────────────────────── */

char *strcat(char *dst, const char *src) {
    char *p = dst + strlen(dst);
    while ((*p++ = *src++)) { }
    return dst;
}

char *strncat(char *dst, const char *src, size_t n) {
    char *p = dst + strlen(dst);
    while (n-- && *src) *p++ = *src++;
    *p = '\0';
    return dst;
}

char *strstr(const char *hay, const char *needle) {
    if (!*needle) return (char *)hay;
    for (; *hay; hay++) {
        const char *a = hay, *b = needle;
        while (*a && *b && *a == *b) { a++; b++; }
        if (!*b) return (char *)hay;
    }
    return NULL;
}

void *memchr(const void *s, int c, size_t n) {
    const unsigned char *p = s;
    while (n--) {
        if (*p == (unsigned char)c) return (void *)p;
        p++;
    }
    return NULL;
}

static int in_set(char c, const char *set) {
    for (; *set; set++) if (*set == c) return 1;
    return 0;
}

char *strpbrk(const char *s, const char *accept) {
    for (; *s; s++) if (in_set(*s, accept)) return (char *)s;
    return NULL;
}

size_t strcspn(const char *s, const char *reject) {
    size_t n = 0;
    while (s[n] && !in_set(s[n], reject)) n++;
    return n;
}

size_t strspn(const char *s, const char *accept) {
    size_t n = 0;
    while (s[n] && in_set(s[n], accept)) n++;
    return n;
}

char *strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

char *strtok_r(char *s, const char *delim, char **save) {
    if (!s) s = *save;
    if (!s) return NULL;
    while (*s && strchr(delim, *s)) s++;
    if (!*s) { *save = s; return NULL; }
    char *start = s;
    while (*s && !strchr(delim, *s)) s++;
    if (*s) { *s = '\0'; *save = s + 1; }
    else *save = s;
    return start;
}

char *strtok(char *s, const char *delim) {
    static char *save;
    return strtok_r(s, delim, &save);
}

/* ── 数字 ───────────────────────────────────────────────────── */

long strtol(const char *s, char **end, int base) {
    if (!s) { if (end) *end = (char *)s; return 0; }
    while (isspace((unsigned char)*s)) s++;
    int neg = 0;
    if (*s == '-' || *s == '+') { neg = (*s == '-'); s++; }
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16; s += 2;
    } else if (base == 0) {
        base = (s[0] == '0') ? 8 : 10;
    }
    long v = 0;
    for (;;) {
        int c = (unsigned char)*s;
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * base + d;
        s++;
    }
    if (end) *end = (char *)s;
    return neg ? -v : v;
}

long atol(const char *s) { return strtol(s, NULL, 10); }
int abs(int v) { return v < 0 ? -v : v; }

/* ── 排序 ───────────────────────────────────────────────────── */

static void swap_bytes(unsigned char *a, unsigned char *b, size_t n) {
    while (n--) { unsigned char t = *a; *a++ = *b; *b++ = t; }
}

void qsort(void *base, size_t nmemb, size_t size,
           int (*cmp)(const void *, const void *)) {
    unsigned char *b = base;
    for (size_t i = 1; i < nmemb; i++) {
        size_t j = i;
        while (j > 0 && cmp(b + (j - 1) * size, b + j * size) > 0) {
            swap_bytes(b + (j - 1) * size, b + j * size, size);
            j--;
        }
    }
}

void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*cmp)(const void *, const void *)) {
    size_t lo = 0, hi = nmemb;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const void *p = (const unsigned char *)base + mid * size;
        int r = cmp(key, p);
        if (r == 0) return (void *)p;
        if (r < 0) hi = mid; else lo = mid + 1;
    }
    return NULL;
}

/* ── 环境 / 进程 ────────────────────────────────────────────── */

char *getenv(const char *name) { (void)name; return NULL; }

void abort(void) {
    WJZKernel_console_puts("\n[libc] abort()\n");
    for (;;) __asm__ volatile("cli; hlt");
}

void exit(int code) {
    WJZKernel_console_printf("\n[libc] exit(%d)\n", code);
    for (;;) __asm__ volatile("cli; hlt");
}

void __wjz_assert_fail(const char *expr, const char *file, int line) {
    WJZKernel_console_printf("\n[libchewing] 断言失败: %s (%s:%d)\n",
                             expr, file, line);
    for (;;) __asm__ volatile("cli; hlt");
}

/* ── 字符分类 ───────────────────────────────────────────────── */

int isdigit(int c)  { return c >= '0' && c <= '9'; }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int isalpha(int c)  { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int isalnum(int c)  { return isalpha(c) || isdigit(c); }
int isspace(int c)  { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }
int isupper(int c)  { return c >= 'A' && c <= 'Z'; }
int islower(int c)  { return c >= 'a' && c <= 'z'; }
int isprint(int c)  { return c >= 0x20 && c < 0x7f; }
int iscntrl(int c)  { return (c >= 0 && c < 0x20) || c == 0x7f; }
int ispunct(int c)  { return isprint(c) && !isalnum(c) && c != ' '; }
int isgraph(int c)  { return isprint(c) && c != ' '; }
int isblank(int c)  { return c == ' ' || c == '\t'; }
int toupper(int c)  { return islower(c) ? c - 'a' + 'A' : c; }
int tolower(int c)  { return isupper(c) ? c - 'A' + 'a' : c; }

/* ── 系统调用垫片 ───────────────────────────────────────────── */

int access(const char *path, int mode) {
    (void)mode;
    return wjz_embed_lookup(path, NULL) ? 0 : -1;
}

int unlink(const char *path) { (void)path; return -1; }
int rename(const char *oldpath, const char *newpath) { (void)oldpath; (void)newpath; return -1; }
int close(int fd) { (void)fd; return -1; }
unsigned int getpagesize(void) { return 4096; }

int stat(const char *path, struct stat *st) { (void)path; (void)st; return -1; }
int mkdir(const char *path, mode_t mode) { (void)path; (void)mode; return -1; }
int open(const char *path, int flags, ...) { (void)path; (void)flags; return -1; }
