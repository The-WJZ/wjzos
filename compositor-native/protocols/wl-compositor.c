/*
 * WJZOS — wl_compositor / wl_surface / wl_region 协议实现
 */
#include "../compositor.h"
#include "../safety.h"
#include <wayland-server.h>
#include <string.h>
#include <stdlib.h>

/* ── wl_region ── */

static void region_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void region_add(struct wl_client *client, struct wl_resource *resource,
                       int32_t x, int32_t y, int32_t width, int32_t height) {
    pixman_region32_t *region = wl_resource_get_user_data(resource);
    pixman_region32_union_rect(region, region, x, y, width, height);
}

static void region_subtract(struct wl_client *client, struct wl_resource *resource,
                            int32_t x, int32_t y, int32_t width, int32_t height) {
    pixman_region32_t *region = wl_resource_get_user_data(resource);
    pixman_region32_t rect;
    pixman_region32_init_rect(&rect, x, y, width, height);
    pixman_region32_subtract(region, region, &rect);
    pixman_region32_fini(&rect);
}

static const struct wl_region_interface region_impl = {
    .destroy   = region_destroy,
    .add       = region_add,
    .subtract  = region_subtract,
};

static void region_resource_destroy(struct wl_resource *resource) {
    pixman_region32_t *region = wl_resource_get_user_data(resource);
    if (region) {
        pixman_region32_fini(region);
        free(region);
    }
}

/* ── wl_surface ── */

static void surface_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void surface_attach(struct wl_client *client, struct wl_resource *resource,
                           struct wl_resource *buffer_resource, int32_t x, int32_t y) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_NULL(surf);

    struct wjz_buffer *buf = NULL;
    if (buffer_resource) {
        buf = wl_resource_get_user_data(buffer_resource);
        /* 防御：客户端传了无效的 buffer object */
        if (!buf) {
            wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT,
                                   "invalid buffer in attach");
            return;
        }
    }

    surf->pending.buffer = buf;
    surf->pending.sx = x;
    surf->pending.sy = y;
}

static void surface_damage(struct wl_client *client, struct wl_resource *resource,
                           int32_t x, int32_t y, int32_t width, int32_t height) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_NULL(surf);
    /* 防御：负尺寸会导致 pixman 整数溢出 */
    if (width <= 0 || height <= 0) return;
    pixman_region32_union_rect(&surf->pending.damage, &surf->pending.damage,
                                x, y, (uint32_t)width, (uint32_t)height);
}

static void surface_frame(struct wl_client *client, struct wl_resource *resource, uint32_t id) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);

    struct wl_resource *callback = wl_resource_create(client, &wl_callback_interface, 1, id);
    if (!callback) {
        wl_resource_post_no_memory(resource);
        return;
    }

    wl_resource_set_user_data(callback, NULL);
    wl_list_insert(surf->pending.frame_callbacks.prev, wl_resource_get_link(callback));
}

static void surface_set_opaque_region(struct wl_client *client, struct wl_resource *resource,
                                       struct wl_resource *region_resource) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    pixman_region32_t *region = NULL;
    if (region_resource) {
        region = wl_resource_get_user_data(region_resource);
    }

    if (region) {
        pixman_region32_copy(&surf->pending.opaque, region);
    } else {
        pixman_region32_clear(&surf->pending.opaque);
    }
}

static void surface_set_input_region(struct wl_client *client, struct wl_resource *resource,
                                      struct wl_resource *region_resource) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    pixman_region32_t *region = NULL;
    if (region_resource) {
        region = wl_resource_get_user_data(region_resource);
    }

    if (region) {
        pixman_region32_copy(&surf->pending.input, region);
    } else {
        /* 空 region = 整个 surface 可接收输入 */
        pixman_region32_clear(&surf->pending.input);
    }
}

static void surface_commit(struct wl_client *client, struct wl_resource *resource) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_NULL(surf);

    /* 应用 pending state → current */
    if (surf->pending.buffer) {
        /* 防御：buffer 可能在 commit 前已被客户端销毁（resource destroy） */
        struct wl_resource *buf_res = surf->pending.buffer->resource;
        if (buf_res && wl_resource_get_user_data(buf_res)) {
            surf->current.buffer = surf->pending.buffer;
            surf->texture_dirty = true;
        } else {
            WJZ_WARN("surface_commit: pending buffer already destroyed, ignoring");
            surf->pending.buffer = NULL;
        }
    }

    surf->current.sx = surf->pending.sx;
    surf->current.sy = surf->pending.sy;

    pixman_region32_copy(&surf->current.damage, &surf->pending.damage);
    pixman_region32_clear(&surf->pending.damage);

    pixman_region32_copy(&surf->current.opaque, &surf->pending.opaque);
    pixman_region32_copy(&surf->current.input, &surf->pending.input);

    /* 转移 frame callbacks */
    wl_list_insert_list(surf->current.frame_callbacks.prev,
                        surf->pending.frame_callbacks.prev);
    wl_list_init(&surf->pending.frame_callbacks);

    /* 如果有 buffer，apply 它 */
    if (surf->current.buffer && surf->current.buffer->apply) {
        surf->current.buffer->apply(surf->current.buffer, surf);
    }

    /* 标记 surface 已映射 */
    if (surf->current.buffer && !surf->mapped) {
        surf->mapped = true;
    }

    /* 触发重绘：标记纹理需要更新，合成定时器会自动处理 */
    surf->texture_dirty = true;
}

static void surface_set_buffer_transform(struct wl_client *client, struct wl_resource *resource,
                                          int32_t transform) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    surf->pending.transform = transform;
}

static void surface_set_buffer_scale(struct wl_client *client, struct wl_resource *resource,
                                      int32_t scale) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    if (scale <= 0) {
        wl_resource_post_error(resource, WL_SURFACE_ERROR_INVALID_SCALE,
                               "invalid buffer scale: %d", scale);
        return;
    }
    surf->pending.scale = scale;
}

static void surface_damage_buffer(struct wl_client *client, struct wl_resource *resource,
                                   int32_t x, int32_t y, int32_t width, int32_t height) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    /* 与 surface_damage 相同，但坐标是 buffer 坐标 */
    pixman_region32_union_rect(&surf->current.damage, &surf->current.damage,
                                x, y, width, height);
}

static const struct wl_surface_interface surface_impl = {
    .destroy              = surface_destroy,
    .attach               = surface_attach,
    .damage               = surface_damage,
    .frame                = surface_frame,
    .set_opaque_region    = surface_set_opaque_region,
    .set_input_region     = surface_set_input_region,
    .commit               = surface_commit,
    .set_buffer_transform = surface_set_buffer_transform,
    .set_buffer_scale     = surface_set_buffer_scale,
    .damage_buffer        = surface_damage_buffer,
};

static void surface_state_init(struct wjz_surface_state *state) {
    pixman_region32_init(&state->damage);
    pixman_region32_init(&state->opaque);
    pixman_region32_init_rect(&state->input, INT32_MIN / 2, INT32_MIN / 2,
                               INT32_MAX, INT32_MAX);
    wl_list_init(&state->frame_callbacks);
    wl_list_init(&state->subsurfaces);
    state->scale = 1;
    state->transform = WL_OUTPUT_TRANSFORM_NORMAL;
}

static void surface_state_finish(struct wjz_surface_state *state) {
    pixman_region32_fini(&state->damage);
    pixman_region32_fini(&state->opaque);
    pixman_region32_fini(&state->input);

    /* 释放 frame callbacks */
    struct wl_resource *cb, *tmp;
    wl_resource_for_each_safe(cb, tmp, &state->frame_callbacks) {
        wl_resource_destroy(cb);
    }
}

static void surface_resource_destroy(struct wl_resource *resource) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    if (!surf) return;  /* double-destroy 保护 */

    /* Bug fix: 取消该 surface 上所有动画，防止悬挂指针 */
    if (surf->comp) {
        struct wjz_animation *anim, *anim_tmp;
        wl_list_for_each_safe(anim, anim_tmp, &surf->comp->animations, link) {
            if (anim->surface == surf) {
                anim->surface = NULL;  /* 标记为无效 */
                anim->active = false;
            }
        }
    }

    /* 防御：如果还有活跃的 toplevel/popup 角色，先清理 */
    if (surf->toplevel) {
        surf->toplevel->surface = NULL;
        surf->toplevel = NULL;
    }
    if (surf->popup) {
        surf->popup->surface = NULL;
        surf->popup = NULL;
    }

    surface_state_finish(&surf->current);
    surface_state_finish(&surf->pending);
    if (surf->texture) glDeleteTextures(1, &surf->texture);

    /* 防御：断开所有子 surface 的父指针 */
    struct wjz_subsurface *sub, *sub_tmp;
    wl_list_for_each_safe(sub, sub_tmp, &surf->sub_surfaces, link) {
        sub->parent = NULL;
    }

    wl_list_remove(&surf->link);
    /* 防御：标记为已释放，防止悬挂指针 */
    surf->resource = NULL;
    free(surf);
}

/* ── wl_compositor ── */

static void compositor_create_surface(struct wl_client *client, struct wl_resource *resource,
                                       uint32_t id) {
    struct wjz_compositor *comp = wl_resource_get_user_data(resource);

    struct wjz_surface *surf = calloc(1, sizeof(*surf));
    if (!surf) {
        wl_resource_post_no_memory(resource);
        return;
    }

    surf->resource = wl_resource_create(client, &wl_surface_interface, 6, id);
    if (!surf->resource) {
        free(surf);
        wl_resource_post_no_memory(resource);
        return;
    }

    surf->comp = comp;
    surface_state_init(&surf->current);
    surface_state_init(&surf->pending);
    wl_list_init(&surf->sub_surfaces);
    surf->mapped = false;
    surf->x = 0;
    surf->y = 0;
    surf->texture = 0;
    surf->texture_dirty = true;

    wl_resource_set_implementation(surf->resource, &surface_impl,
                                   surf, surface_resource_destroy);
    wl_list_insert(&comp->surfaces, &surf->link);
}

static void compositor_create_region(struct wl_client *client, struct wl_resource *resource,
                                      uint32_t id) {
    pixman_region32_t *region = calloc(1, sizeof(*region));
    if (!region) {
        wl_resource_post_no_memory(resource);
        return;
    }

    pixman_region32_init(region);

    struct wl_resource *region_resource = wl_resource_create(client, &wl_region_interface, 1, id);
    if (!region_resource) {
        pixman_region32_fini(region);
        free(region);
        wl_resource_post_no_memory(resource);
        return;
    }

    wl_resource_set_implementation(region_resource, &region_impl, region,
                                   region_resource_destroy);
}

static const struct wl_compositor_interface compositor_impl = {
    .create_surface = compositor_create_surface,
    .create_region  = compositor_create_region,
};

static void compositor_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &wl_compositor_interface, 6, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &compositor_impl, data, NULL);
}

void wjz_compositor_protocol_init(struct wjz_compositor *comp) {
    comp->compositor_global = wl_global_create(comp->display, &wl_compositor_interface, 6,
                                                comp, compositor_bind);
}
