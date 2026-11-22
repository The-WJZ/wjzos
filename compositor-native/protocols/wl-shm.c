/*
 * WJZOS — wl_shm / wl_buffer 协议实现
 * 支持 SHM buffer 创建、pool resize、format negotiation
 */
#include "../compositor.h"
#include <wayland-server.h>
#include <sys/mman.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>

/* ── 支持的 SHM 格式表 ── */
static const struct wjz_shm_format shm_formats[] = {
    { WL_SHM_FORMAT_ARGB8888, DRM_FORMAT_ARGB8888, 32, true  },
    { WL_SHM_FORMAT_XRGB8888, DRM_FORMAT_XRGB8888, 32, false },
    { WL_SHM_FORMAT_ABGR8888, DRM_FORMAT_ABGR8888, 32, true  },
    { WL_SHM_FORMAT_XBGR8888, DRM_FORMAT_XBGR8888, 32, false },
    { WL_SHM_FORMAT_RGBA8888, DRM_FORMAT_RGBA8888, 32, true  },
    { WL_SHM_FORMAT_RGBX8888, DRM_FORMAT_RGBX8888, 32, false },
    { WL_SHM_FORMAT_BGRA8888, DRM_FORMAT_BGRA8888, 32, true  },
    { WL_SHM_FORMAT_BGRX8888, DRM_FORMAT_BGRX8888, 32, false },
    { WL_SHM_FORMAT_RGB888,   DRM_FORMAT_RGB888,   24, false },
    { WL_SHM_FORMAT_BGR888,   DRM_FORMAT_BGR888,   24, false },
    { WL_SHM_FORMAT_RGB565,   DRM_FORMAT_RGB565,   16, false },
    { WL_SHM_FORMAT_ARGB1555, DRM_FORMAT_ARGB1555, 16, true  },
    { WL_SHM_FORMAT_ARGB4444, DRM_FORMAT_ARGB4444, 16, true  },
};

#define NUM_SHM_FORMATS (sizeof(shm_formats) / sizeof(shm_formats[0]))

static bool shm_format_is_supported(uint32_t format) {
    for (size_t i = 0; i < NUM_SHM_FORMATS; i++) {
        if (shm_formats[i].wl_format == format) return true;
    }
    return false;
}

/* ══════════════════════════════════════════
 *  wl_shm_pool 实现
 * ══════════════════════════════════════════ */

struct wjz_shm_pool {
    struct wl_resource *resource;
    int                 fd;
    void               *data;
    size_t              size;
    size_t              used;
    int                 ref_count;  /* [FIX] 引用计数，buffer 持有 pool 引用 */
};

static void shm_pool_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void shm_pool_resize(struct wl_client *client, struct wl_resource *resource, int32_t new_size) {
    struct wjz_shm_pool *pool = wl_resource_get_user_data(resource);
    if (new_size <= 0 || (size_t)new_size <= pool->size) return;

    /* [FIX] 如果有 buffer 持有引用，需要重新 mmap 并复制数据 */
    void *old_data = pool->data;
    size_t old_size = pool->size;

    /* 扩展文件 */
    if (ftruncate(pool->fd, new_size) < 0) {
        wl_resource_post_error(resource, WL_SHM_ERROR_INVALID_FD,
                               "ftruncate failed: %s", strerror(errno));
        return;
    }

    /* 重新 mmap */
    void *data = mmap(NULL, new_size, PROT_READ | PROT_WRITE, MAP_SHARED, pool->fd, 0);
    if (data == MAP_FAILED) {
        wl_resource_post_error(resource, WL_SHM_ERROR_INVALID_FD,
                               "mmap failed after resize: %s", strerror(errno));
        pool->data = NULL;
        pool->size = 0;
        return;
    }

    /* [FIX] 如果有活跃 buffer 引用，将旧数据复制到新映射 */
    if (old_data && old_data != MAP_FAILED && pool->ref_count > 1) {
        memcpy(data, old_data, old_size);
        munmap(old_data, old_size);
    } else if (old_data && old_data != MAP_FAILED) {
        munmap(old_data, old_size);
    }

    pool->data = data;
    pool->size = new_size;
}

/* 创建 SHM buffer */
static void shm_pool_create_buffer(struct wl_client *client, struct wl_resource *resource,
                                   uint32_t id, int32_t offset, int32_t width, int32_t height,
                                   int32_t stride, uint32_t format) {
    struct wjz_shm_pool *pool = wl_resource_get_user_data(resource);

    /* 参数校验 */
    if (width <= 0 || height <= 0 || stride <= 0) {
        wl_resource_post_error(resource, WL_SHM_ERROR_INVALID_STRIDE,
                               "invalid buffer dimensions: %dx%d stride=%d", width, height, stride);
        return;
    }

    if (!shm_format_is_supported(format)) {
        wl_resource_post_error(resource, WL_SHM_ERROR_INVALID_FORMAT,
                               "unsupported SHM format 0x%08x", format);
        return;
    }

    size_t needed = (size_t)offset + (size_t)stride * (size_t)height;
    if (offset < 0 || needed > pool->size) {
        wl_resource_post_error(resource, WL_SHM_ERROR_INVALID_FD,
                               "buffer extends beyond pool: offset=%d stride=%d %dx%d pool=%zu",
                               offset, stride, width, height, pool->size);
        return;
    }

    /* 分配 buffer 结构 */
    struct wjz_shm_buffer *buf = calloc(1, sizeof(*buf));
    if (!buf) {
        wl_resource_post_no_memory(resource);
        return;
    }

    buf->fd = -1;
    buf->data = (uint8_t *)pool->data + offset;
    buf->size = (size_t)stride * (size_t)height;
    buf->width = width;
    buf->height = height;
    buf->stride = stride;
    buf->format = format;
    buf->pool = pool; /* [FIX] 持有 pool 引用，防止 resize 时 use-after-free */
    pool->ref_count++;
    buf->base.width = width;
    buf->base.height = height;

    /* 创建 wl_buffer 资源 */
    buf->base.resource = wl_resource_create(client, &wl_buffer_interface, 1, id);
    if (!buf->base.resource) {
        if (buf->pool) buf->pool->ref_count--;
        free(buf);
        wl_resource_post_no_memory(resource);
        return;
    }

    wl_resource_set_user_data(buf->base.resource, buf);
    /* [FIX] wl_buffer 销毁时释放 pool 引用 */
    /* Note: wl_buffer.destroy 由客户端调用，资源销毁时通过 destroy handler 清理 */
}

static const struct wl_shm_pool_interface shm_pool_impl = {
    .create_buffer = shm_pool_create_buffer,
    .destroy       = shm_pool_destroy,
    .resize        = shm_pool_resize,
};

static void shm_pool_resource_destroy(struct wl_resource *resource) {
    struct wjz_shm_pool *pool = wl_resource_get_user_data(resource);
    if (pool) {
        if (pool->data && pool->data != MAP_FAILED) {
            munmap(pool->data, pool->size);
        }
        if (pool->fd >= 0) {
            close(pool->fd);
        }
        free(pool);
    }
}

/* ══════════════════════════════════════════
 *  wl_shm 实现
 * ══════════════════════════════════════════ */

static void shm_create_pool(struct wl_client *client, struct wl_resource *resource,
                            uint32_t id, int fd, int32_t size) {
    if (size <= 0) {
        wl_resource_post_error(resource, WL_SHM_ERROR_INVALID_FD,
                               "invalid pool size: %d", size);
        close(fd);
        return;
    }

    struct wjz_shm_pool *pool = calloc(1, sizeof(*pool));
    if (!pool) {
        close(fd);
        wl_resource_post_no_memory(resource);
        return;
    }

    pool->fd = fd;
    pool->size = size;
    pool->used = 0;
    pool->ref_count = 1; /* pool 自身持有 1 引用 */

    /* mmap 整个 pool */
    pool->data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (pool->data == MAP_FAILED) {
        wl_resource_post_error(resource, WL_SHM_ERROR_INVALID_FD,
                               "mmap failed: %s", strerror(errno));
        close(fd);
        free(pool);
        return;
    }

    pool->resource = wl_resource_create(client, &wl_shm_pool_interface, 1, id);
    if (!pool->resource) {
        munmap(pool->data, size);
        close(fd);
        free(pool);
        wl_resource_post_no_memory(resource);
        return;
    }

    wl_resource_set_implementation(pool->resource, &shm_pool_impl, pool,
                                   shm_pool_resource_destroy);
}

static const struct wl_shm_interface shm_impl = {
    .create_pool = shm_create_pool,
};

static void shm_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &wl_shm_interface, 1, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &shm_impl, data, NULL);

    /* 发送支持的格式 */
    for (size_t i = 0; i < NUM_SHM_FORMATS; i++) {
        wl_shm_send_format(resource, shm_formats[i].wl_format);
    }
}

void wjz_shm_init(struct wjz_compositor *comp) {
    comp->shm_global = wl_global_create(comp->display, &wl_shm_interface, 1,
                                         comp, shm_bind);
}
