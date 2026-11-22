/*
 * WJZOS — wl_subcompositor / wl_subsurface 协议实现
 * 子 surface 支持：视频播放器叠加、复杂 UI 组合
 */
#include "../compositor.h"
#include "../safety.h"
#include <wayland-server.h>
#include <string.h>
#include <stdlib.h>

/* ── wl_subsurface ── */

static void subsurface_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void subsurface_set_position(struct wl_client *client, struct wl_resource *resource,
                                     int32_t x, int32_t y) {
    struct wjz_subsurface *sub = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_RESOURCE_NULL(sub, resource, "invalid subsurface in set_position");
    sub->x = x;
    sub->y = y;
}

static void subsurface_place_above(struct wl_client *client, struct wl_resource *resource,
                                    struct wl_resource *sibling_resource) {
    struct wjz_subsurface *sub = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_RESOURCE_NULL(sub, resource, "invalid subsurface in place_above");
    WJZ_RETURN_IF_RESOURCE_NULL(sibling_resource, resource, "invalid sibling in place_above");
    struct wjz_surface *sibling = wl_resource_get_user_data(sibling_resource);
    WJZ_RETURN_IF_RESOURCE_NULL(sibling, sibling_resource, "invalid sibling surface data");
    WJZ_RETURN_IF_NULL(sibling->sub_surfaces.next, sibling_resource, "sibling has no subsurface list");

    /* 防御：不能相对于自己排序 */
    if (sub->surface == sibling) return;

    /* 将 sub 从当前位置移除，放到 sibling 之上 */
    wl_list_remove(&sub->link);
    wl_list_insert(&sibling->sub_surfaces, &sub->link);
}

static void subsurface_place_below(struct wl_client *client, struct wl_resource *resource,
                                    struct wl_resource *sibling_resource) {
    struct wjz_subsurface *sub = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_RESOURCE_NULL(sub, resource, "invalid subsurface in place_below");
    WJZ_RETURN_IF_RESOURCE_NULL(sibling_resource, resource, "invalid sibling in place_below");
    struct wjz_surface *sibling = wl_resource_get_user_data(sibling_resource);
    WJZ_RETURN_IF_RESOURCE_NULL(sibling, sibling_resource, "invalid sibling surface data");
    WJZ_RETURN_IF_NULL(sibling->sub_surfaces.next, sibling_resource, "sibling has no subsurface list");

    /* 防御：不能相对于自己排序 */
    if (sub->surface == sibling) return;

    wl_list_remove(&sub->link);
    wl_list_insert(sibling->sub_surfaces.prev, &sub->link);
}

static void subsurface_set_sync(struct wl_client *client, struct wl_resource *resource) {
    struct wjz_subsurface *sub = wl_resource_get_user_data(resource);
    sub->sync = true;
    sub->desync = false;
}

static void subsurface_set_desync(struct wl_client *client, struct wl_resource *resource) {
    struct wjz_subsurface *sub = wl_resource_get_user_data(resource);
    sub->desync = true;
    sub->sync = false;
}

static const struct wl_subsurface_interface subsurface_impl = {
    .destroy       = subsurface_destroy,
    .set_position  = subsurface_set_position,
    .place_above   = subsurface_place_above,
    .place_below   = subsurface_place_below,
    .set_sync      = subsurface_set_sync,
    .set_desync    = subsurface_set_desync,
};

static void subsurface_resource_destroy(struct wl_resource *resource) {
    struct wjz_subsurface *sub = wl_resource_get_user_data(resource);
    if (sub) {
        if (sub->surface) {
            sub->surface->sub_surfaces.next = NULL; /* 清除角色标记 */
        }
        wl_list_remove(&sub->link);
        free(sub);
    }
}

/* ── wl_subcompositor ── */

static void subcompositor_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void subcompositor_get_subsurface(struct wl_client *client, struct wl_resource *resource,
                                          uint32_t id, struct wl_resource *surface_resource,
                                          struct wl_resource *parent_resource) {
    WJZ_RETURN_IF_RESOURCE_NULL(surface_resource, resource, "invalid surface for subsurface");
    WJZ_RETURN_IF_RESOURCE_NULL(parent_resource, resource, "invalid parent for subsurface");

    struct wjz_surface *surf = wl_resource_get_user_data(surface_resource);
    WJZ_RETURN_IF_RESOURCE_NULL(surf, surface_resource, "invalid surface data");
    struct wjz_surface *parent = wl_resource_get_user_data(parent_resource);
    WJZ_RETURN_IF_RESOURCE_NULL(parent, parent_resource, "invalid parent data");

    /* 检查 surface 是否已经是子 surface 或有其他角色 */
    if (surf->toplevel || surf->popup) {
        wl_resource_post_error(resource, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE,
                               "surface already has a role");
        return;
    }

    /* 不能成为自己的子 surface */
    if (surf == parent) {
        wl_resource_post_error(resource, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE,
                               "cannot be its own parent");
        return;
    }

    /* 检查循环 */
    struct wjz_surface *p = parent;
    while (p) {
        if (p == surf) {
            wl_resource_post_error(resource, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE,
                                   "circular subsurface relationship");
            return;
        }
        /* 简化：只检查直接父级 */
        break;
    }

    struct wjz_subsurface *sub = calloc(1, sizeof(*sub));
    if (!sub) {
        wl_resource_post_no_memory(resource);
        return;
    }

    sub->resource = wl_resource_create(client, &wl_subsurface_interface, 1, id);
    if (!sub->resource) {
        free(sub);
        wl_resource_post_no_memory(resource);
        return;
    }

    sub->surface = surf;
    sub->parent = parent;
    sub->x = 0;
    sub->y = 0;
    sub->sync = true;  /* 默认同步模式 */

    wl_resource_set_implementation(sub->resource, &subsurface_impl,
                                   sub, subsurface_resource_destroy);

    /* 将子 surface 添加到父的子 surface 列表 */
    wl_list_insert(parent->sub_surfaces.prev, &sub->link);
}

static const struct wl_subcompositor_interface subcompositor_impl = {
    .destroy           = subcompositor_destroy,
    .get_subsurface    = subcompositor_get_subsurface,
};

static void subcompositor_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &wl_subcompositor_interface, 1, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &subcompositor_impl, data, NULL);
}

void wjz_subcompositor_init(struct wjz_compositor *comp) {
    comp->subcompositor_global = wl_global_create(comp->display,
                                                   &wl_subcompositor_interface, 1,
                                                   comp, subcompositor_bind);
}
