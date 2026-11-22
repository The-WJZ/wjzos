/*
 * libc/stdlib.h — 最小 stdlib (malloc 由 heap.c 提供)
 */

#ifndef WJZ_LIBC_STDLIB_H
#define WJZ_LIBC_STDLIB_H

#include <stddef.h>

void *malloc(size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void  free(void *ptr);

void  abort(void);
void  exit(int code);

int   atoi(const char *s);
long  atol(const char *s);
long  strtol(const char *s, char **end, int base);
int   abs(int v);

char *getenv(const char *name);

void  qsort(void *base, size_t nmemb, size_t size,
            int (*cmp)(const void *, const void *));
void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*cmp)(const void *, const void *));

#endif /* WJZ_LIBC_STDLIB_H */
