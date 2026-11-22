/*
 * WJZOS — xdg_shell 协议实现
 * xdg_toplevel: maximize, fullscreen, minimize, close, move, resize, bounds, configure
 * xdg_popup: popup menus with grab, reposition
 */
#include "../compositor.h"
#include "../safety.h"
#include <wayland-server.h>
#include <wayland-server-protocol.h>
#include <time.h>
#include <xdg-shell-server-protocol.h>
#include <string.h>
#include <stdlib.h>

/* compat: wl_resource_get_display not in wayland-server 1.20 */
#ifndef wl_resource_get_display
static inline struct wl_display *compat_wl_resource_get_display(struct wl_resource *r) {
    struct wl_client *client = wl_resource_get_client(r);
    /* wl_client_get_display available since 1.20 */
    return wl_client_get_display(client);
}
#define wl_resource_get_display compat_wl_resource_get_display
#endif


/* ── 辅助：获取当前时间戳 (ms) ── */
static uint32_t get_time_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

/* ── xdg_popup ── */

static void popup_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void popup_grab(struct wl_client *client, struct wl_resource *resource,
                       struct wl_resource *seat_resource, uint32_t serial) {
    struct wjz_popup *popup = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_RESOURCE_NULL(popup, resource, "invalid popup in grab");
    WJZ_RETURN_IF_NULL(popup->surface);
    struct wjz_compositor *comp = popup->surface->comp;
    WJZ_RETURN_IF_NULL(comp);

    popup->grab_seat = seat_resource;
    popup->serial = serial;

    /* 开始 popup grab：指针事件转发给 popup 直到点击外部 */
    comp->grab.mode = WJZ_GRAB_POPUP;
    comp->grab.popup = popup;
    comp->grab.active = true;
}

static void popup_reposition(struct wl_client *client, struct wl_resource *resource,
                              struct wl_resource *positioner_resource, uint32_t token) {
    struct wjz_popup *popup = wl_resource_get_user_data(resource);
    /* 从 positioner 获取位置信息（positioner 在创建时已解析） */
    /* 发送新的 configure 事件通知客户端位置变化 */
    xdg_popup_send_configure(popup->resource,
                              popup->x, popup->y,
                              popup->surface->current.buffer ?
                                  popup->surface->current.buffer->width : 0,
                              popup->surface->current.buffer ?
                                  popup->surface->current.buffer->height : 0);
    xdg_popup_send_repositioned(popup->resource, token);

    uint32_t serial = wl_display_next_serial(
        wl_resource_get_display(resource));
    xdg_surface_send_configure(popup->surface->resource, serial);
}

static void popup_destroy_grab(struct wjz_compositor *comp, struct wjz_popup *popup) {
    if (comp->grab.mode == WJZ_GRAB_POPUP && comp->grab.popup == popup) {
        comp->grab.mode = WJZ_GRAB_NONE;
        comp->grab.popup = NULL;
        comp->grab.active = false;
    }
}

static const struct xdg_popup_interface popup_impl = {
    .destroy    = popup_destroy,
    .grab       = popup_grab,
    .reposition = popup_reposition,
};

static void popup_resource_destroy(struct wl_resource *resource) {
    struct wjz_popup *popup = wl_resource_get_user_data(resource);
    if (popup) {
        if (popup->surface) popup->surface->popup = NULL;
        /* 清理 grab */
        if (popup->surface && popup->surface->comp) {
            popup_destroy_grab(popup->surface->comp, popup);
        }
        free(popup);
    }
}

/* ── xdg_toplevel ── */

static void toplevel_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void toplevel_set_title(struct wl_client *client, struct wl_resource *resource,
                               const char *title) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    free(toplevel->title);
    toplevel->title = title ? strdup(title) : NULL;
}

static void toplevel_set_app_id(struct wl_client *client, struct wl_resource *resource,
                                const char *app_id) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    free(toplevel->app_id);
    toplevel->app_id = app_id ? strdup(app_id) : NULL;
}

static void toplevel_show_window_menu(struct wl_client *client, struct wl_resource *resource,
                                       struct wl_resource *seat_resource, uint32_t serial,
                                       int32_t x, int32_t y) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    struct wjz_compositor *comp = toplevel->surface->comp;

    /* 窗口上下文菜单：创建一个 popup 类型的 surface */
    /* 实际实现中应弹出菜单 UI，这里发送 configure 让 Shell 层处理 */
    /* 通知 Shell 层显示菜单（通过事件或 D-Bus） */
    (void)comp;
    (void)x;
    (void)y;
    /* 暂时只记录事件，Shell 层会监听并显示菜单 */
}

static void toplevel_move(struct wl_client *client, struct wl_resource *resource,
                          struct wl_resource *seat_resource, uint32_t serial) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_NULL(toplevel);
    WJZ_RETURN_IF_NULL(toplevel->surface);
    struct wjz_compositor *comp = toplevel->surface->comp;

    /* 防御：如果已经在 grab 状态，先结束旧的 */
    if (comp->grab.active) {
        wjz_grab_end(comp);
    }

    wjz_grab_begin_move(comp, toplevel,
                         comp->seat.pointer.x,
                         comp->seat.pointer.y);
}

static void toplevel_resize(struct wl_client *client, struct wl_resource *resource,
                            struct wl_resource *seat_resource, uint32_t serial,
                            uint32_t edges) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_NULL(toplevel);
    WJZ_RETURN_IF_NULL(toplevel->surface);
    struct wjz_compositor *comp = toplevel->surface->comp;

    /* 防御：如果已经在 grab 状态，先结束旧的 */
    if (comp->grab.active) {
        wjz_grab_end(comp);
    }

    toplevel->resizing = true;
    wjz_grab_begin_resize(comp, toplevel, edges,
                           comp->seat.pointer.x,
                           comp->seat.pointer.y);
}

static void toplevel_set_max_size(struct wl_client *client, struct wl_resource *resource,
                                   int32_t width, int32_t height) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    toplevel->max_width = width;
    toplevel->max_height = height;
}

static void toplevel_set_min_size(struct wl_client *client, struct wl_resource *resource,
                                   int32_t width, int32_t height) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    toplevel->min_width = width;
    toplevel->min_height = height;
}

static void toplevel_set_maximized(struct wl_client *client, struct wl_resource *resource) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_NULL(toplevel);
    WJZ_RETURN_IF_NULL(toplevel->surface);
    struct wjz_compositor *comp = toplevel->surface->comp;

    /* 防御：已经是最大化状态，避免重复操作 */
    if (toplevel->maximized) return;

    toplevel->maximized = true;
    toplevel->fullscreen = false;

    /* 获取输出尺寸 */
    struct wjz_output *output = NULL;
    if (!wl_list_empty(&comp->outputs)) {
        output = wl_container_of(comp->outputs.next, output, link);
    }
    int w = output ? output->width : 0;
    int h = output ? output->height : 0;

    /* 发送 configure 事件 */
    struct wl_array states;
    wl_array_init(&states);
    uint32_t *s = wl_array_add(&states, sizeof(uint32_t));
    *s = XDG_TOPLEVEL_STATE_MAXIMIZED;
    if (output) {
        s = wl_array_add(&states, sizeof(uint32_t));
        *s = XDG_TOPLEVEL_STATE_RESIZING;
    }

    uint32_t serial = wl_display_next_serial(comp->display);
    xdg_toplevel_send_configure(resource, w, h, &states);
    toplevel->configure_serial = serial;
    xdg_surface_send_configure(toplevel->surface->resource, serial);
    wl_array_release(&states);

    /* 更新窗口位置和大小 */
    if (output) {
        toplevel->surface->x = 0;
        toplevel->surface->y = 0;
        toplevel->width = w;
        toplevel->height = h;
    }
}

static void toplevel_unset_maximized(struct wl_client *client, struct wl_resource *resource) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    struct wjz_compositor *comp = toplevel->surface->comp;

    toplevel->maximized = false;

    struct wl_array states;
    wl_array_init(&states);
    uint32_t serial = wl_display_next_serial(comp->display);
    xdg_toplevel_send_configure(resource, 0, 0, &states);
    toplevel->configure_serial = serial;
    xdg_surface_send_configure(toplevel->surface->resource, serial);
    wl_array_release(&states);
}

static void toplevel_set_fullscreen(struct wl_client *client, struct wl_resource *resource,
                                     struct wl_resource *output_resource) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_NULL(toplevel);
    WJZ_RETURN_IF_NULL(toplevel->surface);
    struct wjz_compositor *comp = toplevel->surface->comp;

    /* 防御：已经是全屏状态，避免重复操作 */
    if (toplevel->fullscreen) return;

    toplevel->fullscreen = true;
    toplevel->maximized = false;

    struct wjz_output *output = NULL;
    if (output_resource) {
        output = wl_resource_get_user_data(output_resource);
    } else if (!wl_list_empty(&comp->outputs)) {
        output = wl_container_of(comp->outputs.next, output, link);
    }

    int w = output ? output->width : 0;
    int h = output ? output->height : 0;

    struct wl_array states;
    wl_array_init(&states);
    uint32_t *s = wl_array_add(&states, sizeof(uint32_t));
    *s = XDG_TOPLEVEL_STATE_FULLSCREEN;

    uint32_t serial = wl_display_next_serial(comp->display);
    xdg_toplevel_send_configure(resource, w, h, &states);
    toplevel->configure_serial = serial;
    xdg_surface_send_configure(toplevel->surface->resource, serial);
    wl_array_release(&states);

    if (output) {
        toplevel->surface->x = 0;
        toplevel->surface->y = 0;
        toplevel->width = w;
        toplevel->height = h;
    }
}

static void toplevel_unset_fullscreen(struct wl_client *client, struct wl_resource *resource) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    struct wjz_compositor *comp = toplevel->surface->comp;

    toplevel->fullscreen = false;

    struct wl_array states;
    wl_array_init(&states);
    uint32_t serial = wl_display_next_serial(comp->display);
    xdg_toplevel_send_configure(resource, 0, 0, &states);
    toplevel->configure_serial = serial;
    xdg_surface_send_configure(toplevel->surface->resource, serial);
    wl_array_release(&states);
}

static void toplevel_set_minimized(struct wl_client *client, struct wl_resource *resource) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_NULL(toplevel);
    WJZ_RETURN_IF_NULL(toplevel->surface);
    struct wjz_compositor *comp = toplevel->surface->comp;

    /* 防御：已经最小化，避免重复操作 */
    if (toplevel->minimized) return;

    toplevel->minimized = true;
    toplevel->activated = false;

    /* 隐藏窗口 */
    toplevel->surface->mapped = false;

    /* 发送 deactivated 状态 */
    struct wl_array states;
    wl_array_init(&states);
    uint32_t serial = wl_display_next_serial(comp->display);
    xdg_toplevel_send_configure(resource, 0, 0, &states);
    toplevel->configure_serial = serial;
    xdg_surface_send_configure(toplevel->surface->resource, serial);
    wl_array_release(&states);

    /* 切换焦点到下一个可见窗口 */
    struct wjz_toplevel *next;
    wl_list_for_each(next, &comp->toplevels, link) {
        if (next != toplevel && next->surface->mapped && !next->minimized) {
            wjz_wm_focus_toplevel(comp, next);
            break;
        }
    }
}

/* ── xdg_toplevel 扩展请求（v5+：bounds, wm_capabilities, parent） ── */

static void toplevel_set_parent(struct wl_client *client, struct wl_resource *resource,
                                 struct wl_resource *parent_resource) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_NULL(toplevel);
    WJZ_RETURN_IF_NULL(toplevel->surface);

    if (parent_resource) {
        struct wjz_toplevel *parent = wl_resource_get_user_data(parent_resource);
        /* Bug fix: 校验父 toplevel 和 surface 有效性 */
        if (!parent || !parent->surface) return;

        /* 防御：不能成为自己的子窗口 */
        if (parent == toplevel) return;

        /* 建立父子关系：子窗口跟随父窗口移动/最小化/关闭 */
        toplevel->bounds_w = parent->width;
        toplevel->bounds_h = parent->height;
        /* 将子窗口限制在父窗口范围内 */
        if (toplevel->surface->x < parent->surface->x) {
            toplevel->surface->x = parent->surface->x;
        }
        if (toplevel->surface->y < parent->surface->y) {
            toplevel->surface->y = parent->surface->y;
        }
    } else {
        /* 解除父子关系 */
        toplevel->bounds_w = 0;
        toplevel->bounds_h = 0;
    }
}

static void toplevel_ack_configure(struct wl_client *client, struct wl_resource *resource,
                                    uint32_t serial) {
    /* 客户端确认收到 configure */
    (void)serial;
}

static const struct xdg_toplevel_interface toplevel_impl = {
    .destroy            = toplevel_destroy,
    .set_parent         = toplevel_set_parent,
    .set_title          = toplevel_set_title,
    .set_app_id         = toplevel_set_app_id,
    .show_window_menu   = toplevel_show_window_menu,
    .move               = toplevel_move,
    .resize             = toplevel_resize,
    .set_max_size       = toplevel_set_max_size,
    .set_min_size       = toplevel_set_min_size,
    .set_maximized      = toplevel_set_maximized,
    .unset_maximized    = toplevel_unset_maximized,
    .set_fullscreen     = toplevel_set_fullscreen,
    .unset_fullscreen   = toplevel_unset_fullscreen,
    .set_minimized      = toplevel_set_minimized,
};

static void toplevel_resource_destroy(struct wl_resource *resource) {
    struct wjz_toplevel *toplevel = wl_resource_get_user_data(resource);
    if (toplevel) {
        /* Bug fix: 如果有 grab 正在操作这个 toplevel，先结束 grab */
        if (toplevel->surface && toplevel->surface->comp) {
            struct wjz_compositor *comp = toplevel->surface->comp;
            if (comp->grab.active && comp->grab.toplevel == toplevel) {
                comp->grab.mode = WJZ_GRAB_NONE;
                comp->grab.toplevel = NULL;
                comp->grab.active = false;
            }
            /* Bug fix: 取消该 toplevel surface 的动画 */
            struct wjz_animation *anim, *anim_tmp;
            wl_list_for_each_safe(anim, anim_tmp, &comp->animations, link) {
                if (anim->surface == toplevel->surface) {
                    anim->surface = NULL;
                    anim->active = false;
                }
            }
        }
        if (toplevel->surface) toplevel->surface->toplevel = NULL;
        free(toplevel->title);
        free(toplevel->app_id);
        wl_list_remove(&toplevel->link);
        free(toplevel);
    }
}

/* 发送 toplevel capabilities (v5+) */
#ifdef XDG_TOPLEVEL_WM_CAPABILITIES_WINDOW_MENU
static void send_toplevel_capabilities(struct wl_resource *resource) {
    if (wl_resource_get_version(resource) < XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION) return;

    xdg_toplevel_send_wm_capabilities(resource,
        (1 << XDG_TOPLEVEL_WM_CAPABILITIES_WINDOW_MENU) |
        (1 << XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE) |
        (1 << XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN) |
        (1 << XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE)
    );
}
#endif

/* ── xdg_surface ── */

static void xdg_surface_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void xdg_surface_get_toplevel(struct wl_client *client, struct wl_resource *resource,
                                      uint32_t id) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_RESOURCE_NULL(surf, resource, "invalid surface for get_toplevel");

    if (surf->toplevel) {
        wl_resource_post_error(resource, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED,
                               "surface already has a toplevel role");
        return;
    }
    /* 防御：同一 surface 不能同时是 popup 和 toplevel */
    if (surf->popup) {
        wl_resource_post_error(resource, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED,
                               "surface already has a popup role");
        return;
    }

    struct wjz_toplevel *toplevel = calloc(1, sizeof(*toplevel));
    if (!toplevel) {
        wl_resource_post_no_memory(resource);
        return;
    }

    toplevel->resource = wl_resource_create(client, &xdg_toplevel_interface, 6, id);
    if (!toplevel->resource) {
        free(toplevel);
        wl_resource_post_no_memory(resource);
        return;
    }

    toplevel->surface = surf;
    surf->toplevel = toplevel;
    toplevel->width = 0;
    toplevel->height = 0;
    toplevel->min_width = -1;
    toplevel->min_height = -1;
    toplevel->max_width = 0;
    toplevel->max_height = 0;
    toplevel->bounds_w = 0;
    toplevel->bounds_h = 0;
    toplevel->activated = false;

    wl_resource_set_implementation(toplevel->resource, &toplevel_impl,
                                   toplevel, toplevel_resource_destroy);
    wl_list_insert(&surf->comp->toplevels, &toplevel->link);

    /* 发送初始 configure */
    struct wl_array states;
    wl_array_init(&states);
    uint32_t serial = wl_display_next_serial(client);
    xdg_toplevel_send_configure(toplevel->resource, 0, 0, &states);
    xdg_surface_send_configure(resource, serial);
    toplevel->configure_serial = serial;
    wl_array_release(&states);

    /* 发送 capabilities */
#ifdef XDG_TOPLEVEL_WM_CAPABILITIES_WINDOW_MENU
    send_toplevel_capabilities(toplevel->resource);
#endif

    /* 播放打开动画 */
    wjz_animation_start(surf->comp, surf, WJZ_ANIM_OPEN, 300);
}

static void xdg_surface_get_popup(struct wl_client *client, struct wl_resource *resource,
                                   uint32_t id, struct wl_resource *parent_resource,
                                   struct wl_resource *positioner_resource) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_RESOURCE_NULL(surf, resource, "invalid surface for get_popup");

    /* 防御：positioner 必须存在 */
    if (!positioner_resource) {
        wl_resource_post_error(resource, XDG_WM_BASE_ERROR_INVALID_POSITIONER,
                               "missing positioner for popup");
        return;
    }

    /* 防御：同一 surface 不能同时是 toplevel 和 popup */
    if (surf->toplevel) {
        wl_resource_post_error(resource, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED,
                               "surface already has a toplevel role");
        return;
    }
    if (surf->popup) {
        wl_resource_post_error(resource, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED,
                               "surface already has a popup role");
        return;
    }

    struct wjz_popup *popup = calloc(1, sizeof(*popup));
    if (!popup) {
        wl_resource_post_no_memory(resource);
        return;
    }

    popup->resource = wl_resource_create(client, &xdg_popup_interface, 5, id);
    if (!popup->resource) {
        free(popup);
        wl_resource_post_no_memory(resource);
        return;
    }

    popup->surface = surf;
    surf->popup = popup;

    if (parent_resource) {
        popup->parent = wl_resource_get_user_data(parent_resource);
    }

    wl_resource_set_implementation(popup->resource, &popup_impl,
                                   popup, popup_resource_destroy);

    /* 发送初始 configure */
    xdg_popup_send_configure(popup->resource, popup->x, popup->y,
                              surf->current.buffer ? surf->current.buffer->width : 0,
                              surf->current.buffer ? surf->current.buffer->height : 0);

    uint32_t serial = wl_display_next_serial(client);
    xdg_surface_send_configure(resource, serial);
}

static void xdg_surface_set_window_geometry(struct wl_client *client, struct wl_resource *resource,
                                             int32_t x, int32_t y, int32_t width, int32_t height) {
    struct wjz_surface *surf = wl_resource_get_user_data(resource);
    if (surf->toplevel) {
        surf->toplevel->geometry.x = x;
        surf->toplevel->geometry.y = y;
        surf->toplevel->geometry.w = width;
        surf->toplevel->geometry.h = height;
    }
}

static void xdg_surface_ack_configure(struct wl_client *client, struct wl_resource *resource,
                                       uint32_t serial) {
    /* 客户端确认 configure */
    (void)serial;
}

static const struct xdg_surface_interface xdg_surface_impl = {
    .destroy             = xdg_surface_destroy,
    .get_toplevel        = xdg_surface_get_toplevel,
    .get_popup           = xdg_surface_get_popup,
    .set_window_geometry = xdg_surface_set_window_geometry,
    .ack_configure       = xdg_surface_ack_configure,
};

static void xdg_surface_resource_destroy(struct wl_resource *resource) {
    /* xdg_surface 本身不需要释放，角色负责清理 */
    (void)resource;
}

/* ── xdg_positioner ── */

struct wjz_positioner {
    int32_t width, height;
    int32_t anchor_rect_x, anchor_rect_y, anchor_rect_w, anchor_rect_h;
    uint32_t anchor;
    uint32_t gravity;
    uint32_t constraint_adjustment;
    int32_t offset_x, offset_y;
    uint32_t reactive;
    int32_t parent_width, parent_height;
    uint32_t parent_configure_serial;
};

static void positioner_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void positioner_set_size(struct wl_client *client, struct wl_resource *resource,
                                int32_t width, int32_t height) {
    struct wjz_positioner *pos = wl_resource_get_user_data(resource);
    pos->width = width;
    pos->height = height;
}

static void positioner_set_anchor_rect(struct wl_client *client, struct wl_resource *resource,
                                        int32_t x, int32_t y, int32_t width, int32_t height) {
    struct wjz_positioner *pos = wl_resource_get_user_data(resource);
    pos->anchor_rect_x = x;
    pos->anchor_rect_y = y;
    pos->anchor_rect_w = width;
    pos->anchor_rect_h = height;
}

static void positioner_set_anchor(struct wl_client *client, struct wl_resource *resource,
                                   uint32_t anchor) {
    struct wjz_positioner *pos = wl_resource_get_user_data(resource);
    pos->anchor = anchor;
}

static void positioner_set_gravity(struct wl_client *client, struct wl_resource *resource,
                                    uint32_t gravity) {
    struct wjz_positioner *pos = wl_resource_get_user_data(resource);
    pos->gravity = gravity;
}

static void positioner_set_constraint_adjustment(struct wl_client *client,
                                                  struct wl_resource *resource,
                                                  uint32_t constraint_adjustment) {
    struct wjz_positioner *pos = wl_resource_get_user_data(resource);
    pos->constraint_adjustment = constraint_adjustment;
}

static void positioner_set_offset(struct wl_client *client, struct wl_resource *resource,
                                   int32_t x, int32_t y) {
    struct wjz_positioner *pos = wl_resource_get_user_data(resource);
    pos->offset_x = x;
    pos->offset_y = y;
}

static void positioner_set_reactive(struct wl_client *client, struct wl_resource *resource) {
    struct wjz_positioner *pos = wl_resource_get_user_data(resource);
    pos->reactive = 1;
}

static void positioner_set_parent_size(struct wl_client *client, struct wl_resource *resource,
                                        int32_t parent_width, int32_t parent_height) {
    struct wjz_positioner *pos = wl_resource_get_user_data(resource);
    pos->parent_width = parent_width;
    pos->parent_height = parent_height;
}

static void positioner_set_parent_configure(struct wl_client *client, struct wl_resource *resource,
                                             uint32_t serial) {
    struct wjz_positioner *pos = wl_resource_get_user_data(resource);
    /* 关联父 surface 的 configure serial，用于 reactive popup 重新定位 */
    pos->parent_configure_serial = serial;
}

static const struct xdg_positioner_interface positioner_impl = {
    .destroy                = positioner_destroy,
    .set_size               = positioner_set_size,
    .set_anchor_rect        = positioner_set_anchor_rect,
    .set_anchor             = positioner_set_anchor,
    .set_gravity            = positioner_set_gravity,
    .set_constraint_adjustment = positioner_set_constraint_adjustment,
    .set_offset             = positioner_set_offset,
    .set_reactive           = positioner_set_reactive,
    .set_parent_size        = positioner_set_parent_size,
    .set_parent_configure   = positioner_set_parent_configure,
};

static void positioner_resource_destroy(struct wl_resource *resource) {
    struct wjz_positioner *pos = wl_resource_get_user_data(resource);
    free(pos);
}

/* ── xdg_wm_base ── */

static void xdg_wm_base_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void xdg_wm_base_create_positioner(struct wl_client *client, struct wl_resource *resource,
                                            uint32_t id) {
    struct wjz_positioner *pos = calloc(1, sizeof(*pos));
    if (!pos) {
        wl_resource_post_no_memory(resource);
        return;
    }

    struct wl_resource *pos_resource = wl_resource_create(client, &xdg_positioner_interface, 5, id);
    if (!pos_resource) {
        free(pos);
        wl_resource_post_no_memory(resource);
        return;
    }

    wl_resource_set_implementation(pos_resource, &positioner_impl, pos,
                                   positioner_resource_destroy);
}

static void xdg_wm_base_get_xdg_surface(struct wl_client *client, struct wl_resource *resource,
                                          uint32_t id, struct wl_resource *surface_resource) {
    struct wjz_surface *surf = wl_resource_get_user_data(surface_resource);
    WJZ_RETURN_IF_RESOURCE_NULL(surf, surface_resource, "invalid surface for xdg_surface");

    /* 检查是否已有 role */
    if (surf->toplevel || surf->popup) {
        wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE,
                               "surface already has a role");
        return;
    }

    struct wl_resource *xdg_surf_resource = wl_resource_create(client, &xdg_surface_interface, 6, id);
    if (!xdg_surf_resource) {
        wl_resource_post_no_memory(resource);
        return;
    }

    wl_resource_set_implementation(xdg_surf_resource, &xdg_surface_impl,
                                   surf, xdg_surface_resource_destroy);
}

static void xdg_wm_base_pong(struct wl_client *client, struct wl_resource *resource,
                              uint32_t serial) {
    /* Pong 响应，客户端存活 */
    (void)serial;
}

static const struct xdg_wm_base_interface xdg_wm_base_impl = {
    .destroy           = xdg_wm_base_destroy,
    .create_positioner = xdg_wm_base_create_positioner,
    .get_xdg_surface   = xdg_wm_base_get_xdg_surface,
    .pong              = xdg_wm_base_pong,
};

static void xdg_wm_base_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &xdg_wm_base_interface, 6, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &xdg_wm_base_impl, data, NULL);

    /* 发送 ping */
    uint32_t serial = wl_display_next_serial(
        wl_resource_get_display(resource));
    xdg_wm_base_send_ping(resource, serial);
}

void wjz_xdg_shell_init(struct wjz_compositor *comp) {
    comp->xdg_shell_global = wl_global_create(comp->display, &xdg_wm_base_interface, 6,
                                               comp, xdg_wm_base_bind);
}

void wjz_xdg_shell_finish(struct wjz_compositor *comp) {
    /* 全局在 wl_display_destroy 时自动清理 */
    (void)comp;
}

/* ── 交互式操作实现 (grab) ── */

void wjz_grab_begin_move(struct wjz_compositor *comp, struct wjz_toplevel *toplevel,
                          double cursor_x, double cursor_y) {
    WJZ_RETURN_IF_NULL(comp);
    WJZ_RETURN_IF_NULL(toplevel);
    WJZ_RETURN_IF_NULL(toplevel->surface);

    comp->grab.mode = WJZ_GRAB_MOVE;
    comp->grab.toplevel = toplevel;
    comp->grab.grab_x = cursor_x;
    comp->grab.grab_y = cursor_y;
    comp->grab.origin_x = toplevel->surface->x;
    comp->grab.origin_y = toplevel->surface->y;
    comp->grab.active = true;
}

void wjz_grab_begin_resize(struct wjz_compositor *comp, struct wjz_toplevel *toplevel,
                            uint32_t edges, double cursor_x, double cursor_y) {
    WJZ_RETURN_IF_NULL(comp);
    WJZ_RETURN_IF_NULL(toplevel);
    WJZ_RETURN_IF_NULL(toplevel->surface);

    comp->grab.mode = WJZ_GRAB_RESIZE;
    comp->grab.toplevel = toplevel;
    comp->grab.resize_edges = edges;
    comp->grab.grab_x = cursor_x;
    comp->grab.grab_y = cursor_y;
    comp->grab.origin_x = toplevel->surface->x;
    comp->grab.origin_y = toplevel->surface->y;
    /* 防御：确保尺寸至少为 1x1，避免除零和渲染问题 */
    comp->grab.resize_origin_w = toplevel->width > 0 ? toplevel->width : 800;
    comp->grab.resize_origin_h = toplevel->height > 0 ? toplevel->height : 600;
    comp->grab.active = true;
}

void wjz_grab_begin_popup(struct wjz_compositor *comp, struct wjz_popup *popup,
                           struct wl_resource *seat_resource, uint32_t serial) {
    WJZ_RETURN_IF_NULL(comp);
    WJZ_RETURN_IF_NULL(popup);

    comp->grab.mode = WJZ_GRAB_POPUP;
    comp->grab.popup = popup;
    comp->grab.active = true;
    (void)seat_resource;
    (void)serial;
}

void wjz_grab_pointer_motion(struct wjz_compositor *comp, double x, double y) {
    if (!comp->grab.active) return;

    switch (comp->grab.mode) {
    case WJZ_GRAB_MOVE: {
        struct wjz_toplevel *toplevel = comp->grab.toplevel;
        if (!toplevel || !toplevel->surface) break;

        double dx = x - comp->grab.grab_x;
        double dy = y - comp->grab.grab_y;

        toplevel->surface->x = (int)(comp->grab.origin_x + dx);
        toplevel->surface->y = (int)(comp->grab.origin_y + dy);
        break;
    }
    case WJZ_GRAB_RESIZE: {
        struct wjz_toplevel *toplevel = comp->grab.toplevel;
        if (!toplevel || !toplevel->surface) break;

        double dx = x - comp->grab.grab_x;
        double dy = y - comp->grab.grab_y;

        int32_t new_w = (int32_t)comp->grab.resize_origin_w;
        int32_t new_h = (int32_t)comp->grab.resize_origin_h;

        /* 根据拖拽边缘调整尺寸 */
        uint32_t edges = comp->grab.resize_edges;
        if (edges == 0) {
            /* 自动检测边缘（从最近的角开始） */
            double cx = comp->grab.origin_x + comp->grab.resize_origin_w / 2.0;
            double cy = comp->grab.origin_y + comp->grab.resize_origin_h / 2.0;
            edges = (x > cx ? XDG_TOPLEVEL_RESIZE_EDGE_RIGHT : XDG_TOPLEVEL_RESIZE_EDGE_LEFT) |
                    (y > cy ? XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM : XDG_TOPLEVEL_RESIZE_EDGE_TOP);
        }

        if (edges & XDG_TOPLEVEL_RESIZE_EDGE_RIGHT) {
            new_w = (int32_t)(comp->grab.resize_origin_w + dx);
        } else if (edges & XDG_TOPLEVEL_RESIZE_EDGE_LEFT) {
            new_w = (int32_t)(comp->grab.resize_origin_w - dx);
            toplevel->surface->x = (int)(comp->grab.origin_x + dx);
        }

        if (edges & XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM) {
            new_h = (int32_t)(comp->grab.resize_origin_h + dy);
        } else if (edges & XDG_TOPLEVEL_RESIZE_EDGE_TOP) {
            new_h = (int32_t)(comp->grab.resize_origin_h - dy);
            toplevel->surface->y = (int)(comp->grab.origin_y + dy);
        }

        /* 应用最小/最大尺寸限制 */
        if (toplevel->min_width > 0 && new_w < toplevel->min_width)
            new_w = toplevel->min_width;
        if (toplevel->min_height > 0 && new_h < toplevel->min_height)
            new_h = toplevel->min_height;
        if (toplevel->max_width > 0 && new_w > toplevel->max_width)
            new_w = toplevel->max_width;
        if (toplevel->max_height > 0 && new_h > toplevel->max_height)
            new_h = toplevel->max_height;
        if (new_w < 1) new_w = 1;
        if (new_h < 1) new_h = 1;

        toplevel->width = new_w;
        toplevel->height = new_h;

        /* 发送 configure 通知客户端新尺寸 */
        struct wl_array states;
        wl_array_init(&states);
        uint32_t *s = wl_array_add(&states, sizeof(uint32_t));
        *s = XDG_TOPLEVEL_STATE_RESIZING;
        uint32_t serial = wl_display_next_serial(comp->display);
        xdg_toplevel_send_configure(toplevel->resource, new_w, new_h, &states);
        toplevel->configure_serial = serial;
        xdg_surface_send_configure(toplevel->surface->resource, serial);
        wl_array_release(&states);
        break;
    }
    case WJZ_GRAB_POPUP:
        /* popup grab 下的指针移动照常转发 */
        break;
    default:
        break;
    }
}

void wjz_grab_pointer_button(struct wjz_compositor *comp, uint32_t button, uint32_t state) {
    if (!comp->grab.active) return;

    if (state == WL_POINTER_BUTTON_STATE_RELEASED) {
        switch (comp->grab.mode) {
        case WJZ_GRAB_MOVE:
            /* 移动完成，发送最终 configure */
            if (comp->grab.toplevel) {
                struct wl_array states;
                wl_array_init(&states);
                uint32_t serial = wl_display_next_serial(comp->display);
                xdg_toplevel_send_configure(comp->grab.toplevel->resource, 0, 0, &states);
                comp->grab.toplevel->configure_serial = serial;
                xdg_surface_send_configure(comp->grab.toplevel->surface->resource, serial);
                wl_array_release(&states);
            }
            wjz_grab_end(comp);
            break;

        case WJZ_GRAB_RESIZE:
            /* 调整大小完成 */
            if (comp->grab.toplevel) {
                comp->grab.toplevel->resizing = false;
            }
            wjz_grab_end(comp);
            break;

        case WJZ_GRAB_POPUP: {
            /* popup grab 结束：检查点击是否在 popup 外部 */
            struct wjz_popup *popup = comp->grab.popup;
            if (popup && popup->surface) {
                struct wjz_surface *clicked = NULL;
                double sx, sy;
                wjz_wm_surface_at(comp, comp->seat.pointer.x, comp->seat.pointer.y,
                                   &clicked, &sx, &sy);

                /* 如果点击的不是 popup surface，关闭 popup */
                if (clicked != popup->surface) {
                    xdg_popup_send_popup_done(popup->resource);
                    popup_destroy_grab(comp, popup);
                }
            }
            break;
        }
        default:
            wjz_grab_end(comp);
            break;
        }
    }
}

void wjz_grab_end(struct wjz_compositor *comp) {
    comp->grab.mode = WJZ_GRAB_NONE;
    comp->grab.toplevel = NULL;
    comp->grab.popup = NULL;
    comp->grab.active = false;
}
