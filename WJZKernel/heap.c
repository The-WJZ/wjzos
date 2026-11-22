/*
 * heap.c — 内核堆 (给 libchewing 和输入法用)
 *
 * 之前内核只有按页分配 (WJZKernel_mm_alloc_pages), 没有 malloc。
 * libchewing 到处 malloc/calloc/realloc/strdup, 所以补一个简单堆:
 *
 *   - 默认以 64KB (16 页) 为一块 (chunk) 从页分配器要内存;
 *     单次要得比 64KB 大时, 自动要一块更大的 (libchewing 的
 *     ChewingData 就有 190KB, 塞不进 64KB)
 *   - 块内是带头部的空闲链表, 首次适配, 拆分, 释放时与前后相邻块合并
 *   - 头部 32 字节, 天然 16 字节对齐
 *   - 不回收整块给页分配器 (输入法总共只用几 MB, 够用)
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "WJZKernel.h"

#define HEAP_CHUNK_ORDER   4                  /* 16 页 = 64KB */
#define HEAP_CHUNK_SIZE    (4096u << HEAP_CHUNK_ORDER)
#define HEAP_MAX_BYTES     (32u * 1024 * 1024) /* 堆总量上限 32MB */
#define HEAP_MAX_ORDER     8                  /* 页分配器单块上限 1MB */
#define HEAP_MAGIC         0x48454150u        /* "HEAP" */
#define HEAP_MIN_SPLIT     48                 /* 小于这个剩余量就不拆 */

typedef struct heap_blk {
    uint32_t magic;
    uint32_t is_free;
    size_t   size;                 /* 可用字节数 (不含头部) */
    struct heap_blk *prev;
    struct heap_blk *next;
} heap_blk;

#define HDR_SIZE ((sizeof(heap_blk) + 15) & ~(size_t)15)

static heap_blk *g_head;
static size_t g_used;              /* 已分配字节 (统计用) */
static size_t g_total;             /* 已向页分配器要的字节 */

static void chunk_add(size_t need) {
    size_t bytes = HEAP_CHUNK_SIZE;
    while (bytes < need + HDR_SIZE + 64 && bytes < (4096u << HEAP_MAX_ORDER))
        bytes <<= 1;

    if (g_total + bytes > HEAP_MAX_BYTES) {
        WJZKernel_console_puts("[heap] 堆用完了\n");
        return;
    }

    int order = 0;
    while ((4096u << order) < bytes) order++;

    unsigned char *mem = WJZKernel_mm_alloc_pages(order);
    if (!mem) {
        WJZKernel_console_puts("[heap] 页分配失败\n");
        return;
    }
    g_total += bytes;

    heap_blk *b = (heap_blk *)mem;
    b->magic = HEAP_MAGIC;
    b->is_free = 1;
    b->size = bytes - HDR_SIZE;
    b->prev = NULL;
    b->next = g_head;

    if (g_head) g_head->prev = b;
    g_head = b;
}

void *malloc(size_t size) {
    if (!size) return NULL;
    size = (size + 15) & ~(size_t)15;

    for (;;) {
        for (heap_blk *b = g_head; b; b = b->next) {
            if (b->magic != HEAP_MAGIC || !b->is_free || b->size < size) continue;

            if (b->size >= size + HDR_SIZE + HEAP_MIN_SPLIT) {
                heap_blk *rest = (heap_blk *)((unsigned char *)b + HDR_SIZE + size);
                rest->magic = HEAP_MAGIC;
                rest->is_free = 1;
                rest->size = b->size - size - HDR_SIZE;
                rest->prev = b;
                rest->next = b->next;
                if (rest->next) rest->next->prev = rest;

                b->next = rest;
                b->size = size;
            }

            b->is_free = 0;
            g_used += b->size;
            return (unsigned char *)b + HDR_SIZE;
        }

        size_t before = g_total;
        chunk_add(size);
        if (g_total == before) return NULL;
    }
}

static void try_merge(heap_blk *b) {
    if (b->next && b->next->is_free && b->next->magic == HEAP_MAGIC) {
        heap_blk *n = b->next;
        b->size += HDR_SIZE + n->size;
        b->next = n->next;
        if (n->next) n->next->prev = b;
        n->magic = 0;
    }
    if (b->prev && b->prev->is_free && b->prev->magic == HEAP_MAGIC) {
        heap_blk *p = b->prev;
        p->size += HDR_SIZE + b->size;
        p->next = b->next;
        if (b->next) b->next->prev = p;
        b->magic = 0;
    }
}

void free(void *ptr) {
    if (!ptr) return;

    heap_blk *b = (heap_blk *)((unsigned char *)ptr - HDR_SIZE);
    if (b->magic != HEAP_MAGIC) {
        WJZKernel_console_puts("[heap] free(): 指针无效\n");
        return;
    }
    if (b->is_free) return;

    b->is_free = 1;
    g_used -= b->size;
    try_merge(b);
}

void *calloc(size_t nmemb, size_t size) {
    if (!nmemb || !size) return NULL;
    size_t total = nmemb * size;
    if (size && total / size != nmemb) return NULL;
    void *p = malloc(total);
    if (p) memset(p, 0, total);
    return p;
}

void *realloc(void *ptr, size_t size) {
    if (!ptr) return malloc(size);
    if (!size) { free(ptr); return NULL; }

    heap_blk *b = (heap_blk *)((unsigned char *)ptr - HDR_SIZE);
    if (b->magic != HEAP_MAGIC) {
        WJZKernel_console_puts("[heap] realloc(): 指针无效\n");
        return NULL;
    }

    size_t want = (size + 15) & ~(size_t)15;
    if (b->size >= want) return ptr;

    heap_blk *n = b->next;
    if (n && n->is_free && n->magic == HEAP_MAGIC &&
        b->size + HDR_SIZE + n->size >= want) {
        b->size += HDR_SIZE + n->size;
        b->next = n->next;
        if (n->next) n->next->prev = b;
        n->magic = 0;

        if (b->size >= want + HDR_SIZE + HEAP_MIN_SPLIT) {
            heap_blk *rest = (heap_blk *)((unsigned char *)b + HDR_SIZE + want);
            rest->magic = HEAP_MAGIC;
            rest->is_free = 1;
            rest->size = b->size - want - HDR_SIZE;
            rest->prev = b;
            rest->next = b->next;
            if (rest->next) rest->next->prev = rest;

            b->next = rest;
            b->size = want;
        }
        g_used += b->size;
        return ptr;
    }

    void *np = malloc(size);
    if (!np) return NULL;
    memcpy(np, ptr, b->size < size ? b->size : size);
    free(ptr);
    return np;
}

void WJZKernel_heap_stats(size_t *used, size_t *total) {
    if (used) *used = g_used;
    if (total) *total = g_total;
}
