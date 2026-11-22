/*
 * WJZOS — 防御性编程工具宏
 * 防止客户端瞎传参数 / 内部状态错乱 / 资源已销毁还在用
 *
 * 用法: #include "safety.h"
 */
#pragma once

#include <stdio.h>
#include <stdlib.h>

/* ── 带日志的 NULL 检查 ── */
#define WJZ_RETURN_IF_NULL(ptr, ...)                                         \
    do {                                                                     \
        if (!(ptr)) {                                                        \
            fprintf(stderr, "wjzos: NULL check failed: %s at %s:%d\n",      \
                    #ptr, __FILE__, __LINE__);                               \
            return __VA_ARGS__;                                              \
        }                                                                    \
    } while (0)

/* ── Wayland 资源 NULL 检查（客户端发了无效 object_id） ── */
#define WJZ_RETURN_IF_RESOURCE_NULL(ptr, resource, msg, ...)                 \
    do {                                                                     \
        if (!(ptr)) {                                                        \
            fprintf(stderr, "wjzos: invalid resource: %s at %s:%d\n",       \
                    msg, __FILE__, __LINE__);                                \
            if ((resource))                                                  \
                wl_resource_post_error(resource,                             \
                    WL_DISPLAY_ERROR_INVALID_OBJECT, "%s", msg);             \
            return __VA_ARGS__;                                              \
        }                                                                    \
    } while (0)

/* ── 范围检查 ── */
#define WJZ_CLAMP(val, lo, hi) ((val) < (lo) ? (lo) : ((val) > (hi) ? (hi) : (val)))

/* ── 除零保护 ── */
#define WJZ_SAFE_DIV(a, b, fallback) ((b) != 0 ? (a) / (b) : (fallback))

/* ── free 后置 NULL（防 double-free） ── */
#define WJZ_SAFE_FREE(ptr) do { free(ptr); (ptr) = NULL; } while (0)

/* ── 日志宏 ── */
#define WJZ_WARN(fmt, ...) \
    fprintf(stderr, "wjzos WARN [%s:%d] " fmt "\n", __FILE__, __LINE__, ##__VA_ARGS__)

#define WJZ_DEBUG(fmt, ...) \
    fprintf(stderr, "wjzos DEBUG [%s:%d] " fmt "\n", __FILE__, __LINE__, ##__VA_ARGS__)
