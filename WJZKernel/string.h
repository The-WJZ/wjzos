/*
 * string.h — WJZOS 内核自带的内存/字符串函数声明
 *
 * 为什么自己带一份:
 *   内核用 -ffreestanding 编译, libc 里那 11 个函数的**实现**在 klib.c
 *   (内核自己的, 不链 libc)。但**声明**以前是靠系统 <string.h> ——
 *   那是 glibc/MinGW 才有的头。换成 freestanding 目标
 *   (clang --target=x86_64-unknown-none) 后这个头就不存在了。
 *
 *   这里把 klib.c 实际提供的 11 个函数声明出来, 放在 WJZKernel/ 下,
 *   构建旗标里的 -I. 会让它在 Linux / MinGW / clang freestanding 三种
 *   环境下都优先命中 —— 行为完全一致, 不再依赖宿主系统的 libc。
 *
 * 声明集合 = klib.c 里的定义, 一个不多一个不少 (扫过全部 19 个源文件)。
 */

#ifndef WJZKERNEL_STRING_H
#define WJZKERNEL_STRING_H

#include <stddef.h>   /* size_t (clang 内建头) */

void  *memcpy(void *dst, const void *src, size_t n);
void  *memmove(void *dst, const void *src, size_t n);
void  *memset(void *dst, int c, size_t n);
int    memcmp(const void *a, const void *b, size_t n);

size_t strlen(const char *s);
int    strcmp(const char *a, const char *b);
int    strncmp(const char *a, const char *b, size_t n);
char  *strcpy(char *dst, const char *src);
char  *strncpy(char *dst, const char *src, size_t n);
char  *strchr(const char *s, int c);
char  *strrchr(const char *s, int c);

/* 下面这些是 libchewing 用到的, 实现放在 libc/shim.c (内核自己那份
 * 仍然只在 klib.c 里, 两边不重叠)。 */
char  *strcat(char *dst, const char *src);
char  *strncat(char *dst, const char *src, size_t n);
char  *strstr(const char *hay, const char *needle);
char  *strdup(const char *s);
char  *strtok(char *s, const char *delim);
char  *strtok_r(char *s, const char *delim, char **save);
char  *strpbrk(const char *s, const char *accept);
void  *memchr(const void *s, int c, size_t n);
size_t strspn(const char *s, const char *accept);
size_t strcspn(const char *s, const char *reject);

#endif /* WJZKERNEL_STRING_H */
