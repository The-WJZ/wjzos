/*
 * libc/stdio.h — 给移植进内核的 libchewing 用的最小 stdio
 *
 * 内核没有 libc, 但 libchewing 只用到很少一部分: fopen/fscanf 读
 * pinyin.tab, fopen("w+b") 建用户词库文件, 以及 snprintf/sprintf。
 * 这里的 FILE 是我们自己的内存文件:
 *   - 只读: 指向嵌入在内核里的数据块 (词库/拼音表)
 *   - 可写: 堆上的一块缓冲, 关掉就丢 (没有持久化)
 */

#ifndef WJZ_LIBC_STDIO_H
#define WJZ_LIBC_STDIO_H

#include <stddef.h>
#include <stdarg.h>

typedef struct WJZKernel_FILE FILE;

struct WJZKernel_FILE {
    const unsigned char *data;   /* 只读数据 (嵌入表) */
    size_t size;                 /* 当前有效长度 */
    size_t pos;                  /* 读写位置 */
    unsigned char *wbuf;         /* 可写文件的缓冲 */
    size_t wcap;                 /* 缓冲容量 */
    int writable;
    int eof;
};

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

#define EOF (-1)

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

FILE *fopen(const char *path, const char *mode);
int   fclose(FILE *f);
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *f);
size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *f);
int   fgetc(FILE *f);
char *fgets(char *s, int n, FILE *f);
int   fputc(int c, FILE *f);
int   fscanf(FILE *f, const char *fmt, ...);
int   fprintf(FILE *f, const char *fmt, ...);
int   printf(const char *fmt, ...);
int   sprintf(char *buf, const char *fmt, ...);
int   snprintf(char *buf, size_t size, const char *fmt, ...);
int   vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int   fflush(FILE *f);
int   fseek(FILE *f, long off, int whence);
long  ftell(FILE *f);
int   rename(const char *oldpath, const char *newpath);

#endif /* WJZ_LIBC_STDIO_H */
