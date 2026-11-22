/*
 * WJZOS — wlr-layer-shell 协议实现
 * 状态栏、通知、覆盖层协议
 *
 * 不依赖 wlr-protocols，使用内联协议定义。
 * 支持 4 个层级：background, bottom, top, overlay
 */
#include "../compositor.h"
#include "../safety.h"
#include <wayland-server.h>
#include <wayland-server-protocol.h>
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


/* ── Layer Shell 协议常量 ── */
enum zwlr_layer_shell_v1_layer {
    ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND = 0,
    ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM     = 1,
    ZWLR_LAYER_SHELL_V1_LAYER_TOP        = 2,
    ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY    = 3,
};

enum zwlr_layer_surface_v1_anchor {
    ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP    = 1 << 0,
    ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM = 1 << 1,
    ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT   = 1 << 2,
    ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT  = 1 << 3,
};

/* ── Layer Surface ── */
struct wjz_layer_surface {
    struct wl_resource     *resource;
    struct wjz_surface     *surface;
    struct wjz_output      *output;
    uint32_t                layer;
    /* 锚定和尺寸 */
    uint32_t                anchor;
    int32_t                 width, height;
    int32_t                 margin[4]; /* top, right, bottom, left */
    uint32_t                keyboard_interactivity;
    uint32_t                exclusive_zone;
    /* 配置 */
    uint32_t                configure_serial;
    uint32_t                pending_serial;
    struct wl_list          link;
};

/* ── Layer Shell ── */
struct wjz_layer_shell {
    struct wl_global       *global;
    struct wjz_compositor  *comp;
    struct wl_list          surfaces;
};

/* ── 辅助：计算 layer surface 在输出上的位置和尺寸 ── */
static void layer_surface_calc_geometry(struct wjz_layer_surface *ls,
                                         int32_t *ox, int32_t *oy,
                                         int32_t *ow, int32_t *oh) {
    struct wjz_output *output = ls->output;
    int32_t out_w = output ? output->width : 1920;
    int32_t out_h = output ? output->height : 1080;

    /* 初始尺寸 */
    int32_t w = ls->width > 0 ? ls->width : out_w;
    int32_t h = ls->height > 0 ? ls->height : out_h;
    int32_t x = 0, y = 0;

    /* 根据锚定计算位置 */
    bool anchor_top    = ls->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    bool anchor_bottom = ls->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
    bool anchor_left   = ls->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    bool anchor_right  = ls->anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;

    /* 水平位置 */
    if (anchor_left && anchor_right) {
        /* 左右都锚定：拉伸到全宽 */
        w = out_w;
        x = 0;
    } else if (anchor_left) {
        x = ls->margin[3]; /* left margin */
    } else if (anchor_right) {
        x = out_w - w - ls->margin[1]; /* right margin */
    } else {
        /* 居中 */
        x = (out_w - w) / 2;
    }

    /* 垂直位置 */
    if (anchor_top && anchor_bottom) {
        /* 上下都锚定：拉伸到全高 */
        h = out_h;
        y = 0;
    } else if (anchor_top) {
        y = ls->margin[0]; /* top margin */
    } else if (anchor_bottom) {
        y = out_h - h - ls->margin[2]; /* bottom margin */
    } else {
        /* 居中 */
        y = (out_h - h) / 2;
    }

    /* 应用 exclusive zone */
    if (ls->exclusive_zone > 0) {
        if (anchor_top && !anchor_bottom) {
            y = ls->margin[0];
        } else if (anchor_bottom && !anchor_top) {
            y = out_h - h - ls->margin[2];
        }
    }

    if (ox) *ox = x;
    if (oy) *oy = y;
    if (ow) *ow = w;
    if (oh) *oh = h;
}

/* ── 发送 configure 事件 ── */
static void layer_surface_send_configure(struct wjz_layer_surface *ls) {
    int32_t x, y, w, h;
    layer_surface_calc_geometry(ls, &x, &y, &w, &h);

    uint32_t serial = wl_display_next_serial(
        wl_resource_get_display(ls->resource));
    ls->configure_serial = serial;
    ls->pending_serial = serial;

    /* 通知 surface 新的位置和尺寸 */
    if (ls->surface) {
        ls->surface->x = x;
        ls->surface->y = y;
    }

    /* 注意：这里无法直接发送 zwlr_layer_surface_v1.configure 事件，
     * 因为 wl_surface_interface 不支持自定义事件。
     * 完整实现需要注册独立的 layer_surface 接口。暂时通过位置更新通知客户端。 */
    (void)w;
    (void)h;
}

/* ── Layer Surface 请求处理 ── */

static void layer_surface_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void layer_surface_ack_configure(struct wl_client *client, struct wl_resource *resource,
                                         uint32_t serial) {
    (void)serial;
}

static void layer_surface_set_size(struct wl_client *client, struct wl_resource *resource,
                                    uint32_t width, uint32_t height) {
    struct wjz_layer_surface *ls = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_RESOURCE_NULL(ls, resource, "invalid layer_surface in set_size");
    /* 防御：拒绝 0 尺寸 */
    if (width == 0 && height == 0) return;
    ls->width = (int32_t)width;
    ls->height = (int32_t)height;
}

static void layer_surface_set_anchor(struct wl_client *client, struct wl_resource *resource,
                                      uint32_t anchor) {
    struct wjz_layer_surface *ls = wl_resource_get_user_data(resource);
    ls->anchor = anchor;
}

static void layer_surface_set_exclusive_zone(struct wl_client *client, struct wl_resource *resource,
                                              int32_t zone) {
    struct wjz_layer_surface *ls = wl_resource_get_user_data(resource);
    ls->exclusive_zone = zone;
}

static void layer_surface_set_margin(struct wl_client *client, struct wl_resource *resource,
                                      int32_t top, int32_t right, int32_t bottom, int32_t left) {
    struct wjz_layer_surface *ls = wl_resource_get_user_data(resource);
    ls->margin[0] = top;
    ls->margin[1] = right;
    ls->margin[2] = bottom;
    ls->margin[3] = left;
}

static void layer_surface_set_keyboard_interactivity(struct wl_client *client,
                                                       struct wl_resource *resource,
                                                       uint32_t keyboard_interactivity) {
    struct wjz_layer_surface *ls = wl_resource_get_user_data(resource);
    ls->keyboard_interactivity = keyboard_interactivity;
}

static void layer_surface_get_popup(struct wl_client *client, struct wl_resource *resource,
                                     struct wl_resource *popup_resource) {
    struct wjz_layer_surface *ls = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_RESOURCE_NULL(ls, resource, "invalid layer_surface in get_popup");
    WJZ_RETURN_IF_RESOURCE_NULL(popup_resource, resource, "invalid popup_resource in get_popup");

    struct wjz_surface *popup_surf = wl_resource_get_user_data(popup_resource);
    WJZ_RETURN_IF_RESOURCE_NULL(popup_surf, popup_resource, "invalid popup surface in get_popup");

    /* 将 popup 关联到 layer surface */
    if (popup_surf->popup) {
        popup_surf->popup->parent = ls->surface;
        /* popup 位置相对于 layer surface */
        popup_surf->x = ls->surface->x;
        popup_surf->y = ls->surface->y;
    }
}

static void layer_surface_set_position(struct wl_client *client, struct wl_resource *resource,
                                        int32_t x, int32_t y) {
    /* v3+: 设置位置偏移（不是所有 layer shell 都支持） */
    (void)resource;
    (void)x;
    (void)y;
}

/* ── 请求分发表 ── */

/* 使用静态索引映射 Wayland 请求到处理函数 */
typedef void (*layer_surface_request_func)(struct wl_client *, struct wl_resource *, ...);

static void layer_surface_request_handler(struct wl_resource *resource,
                                           uint32_t opcode,
                                           union wl_argument *args) {
    struct wjz_layer_surface *ls = wl_resource_get_user_data(resource);
    struct wl_client *client = wl_resource_get_client(resource);

    switch (opcode) {
    case 0: /* destroy */
        layer_surface_destroy(client, resource);
        break;
    case 1: /* ack_configure */
        layer_surface_ack_configure(client, resource, args[0].u);
        break;
    case 2: /* set_size */
        layer_surface_set_size(client, resource, args[0].u, args[1].u);
        break;
    case 3: /* set_anchor */
        layer_surface_set_anchor(client, resource, args[0].u);
        break;
    case 4: /* set_exclusive_zone */
        layer_surface_set_exclusive_zone(client, resource, args[0].i);
        break;
    case 5: /* set_margin */
        layer_surface_set_margin(client, resource,
                                  args[0].i, args[1].i, args[2].i, args[3].i);
        break;
    case 6: /* set_keyboard_interactivity */
        layer_surface_set_keyboard_interactivity(client, resource, args[0].u);
        break;
    case 7: /* get_popup */
        layer_surface_get_popup(client, resource, args[0].o);
        break;
    case 8: /* set_position (v3) */
        layer_surface_set_position(client, resource, args[0].i, args[1].i);
        break;
    default:
        wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "unknown layer_surface opcode: %u", opcode);
        break;
    }
}

static void layer_surface_resource_destroy(struct wl_resource *resource) {
    struct wjz_layer_surface *ls = wl_resource_get_user_data(resource);
    if (ls) {
        if (ls->surface) {
            /* 解除关联 */
        }
        wl_list_remove(&ls->link);
        free(ls);
    }
}

/* ── Layer Shell 请求处理 ── */

static void layer_shell_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void layer_shell_get_layer_surface(struct wl_client *client, struct wl_resource *resource,
                                           uint32_t id, struct wl_resource *surface_resource,
                                           struct wl_resource *output_resource,
                                           uint32_t layer, const char *namespace) {
    struct wjz_layer_shell *lshell = wl_resource_get_user_data(resource);
    WJZ_RETURN_IF_RESOURCE_NULL(lshell, resource, "invalid layer_shell");
    WJZ_RETURN_IF_RESOURCE_NULL(surface_resource, resource, "invalid surface for layer_surface");

    struct wjz_surface *surf = wl_resource_get_user_data(surface_resource);
    WJZ_RETURN_IF_RESOURCE_NULL(surf, surface_resource, "invalid surface data");

    if (layer > ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY) {
        wl_resource_post_error(resource, 0, "invalid layer: %u", layer);
        return;
    }

    struct wjz_layer_surface *ls = calloc(1, sizeof(*ls));
    if (!ls) {
        wl_resource_post_no_memory(resource);
        return;
    }

    /* 创建 layer_surface 资源 */
    ls->resource = wl_resource_create(client, &wl_surface_interface, 4, id);
    if (!ls->resource) {
        free(ls);
        wl_resource_post_no_memory(resource);
        return;
    }

    ls->surface = surf;
    ls->layer = layer;
    if (output_resource) {
        ls->output = wl_resource_get_user_data(output_resource);
    } else if (!wl_list_empty(&lshell->comp->outputs)) {
        ls->output = wl_container_of(lshell->comp->outputs.next, ls->output, link);
    }

    /* 设置请求处理器 */
    wl_resource_set_dispatcher(ls->resource, layer_surface_request_handler,
                               NULL, ls, layer_surface_resource_destroy);
    wl_list_insert(&lshell->surfaces, &ls->link);

    /* 标记 surface 为已映射（layer surface 创建即可见） */
    surf->mapped = true;

    /* 发送初始 configure 事件 */
    layer_surface_send_configure(ls);
}

static void layer_shell_request_handler(struct wl_resource *resource,
                                         uint32_t opcode,
                                         union wl_argument *args) {
    struct wl_client *client = wl_resource_get_client(resource);

    switch (opcode) {
    case 0: /* destroy */
        layer_shell_destroy(client, resource);
        break;
    case 1: /* get_layer_surface */
        layer_shell_get_layer_surface(client, resource,
                                       args[0].u,      /* id */
                                       args[1].o,      /* surface */
                                       args[2].o,      /* output */
                                       args[3].u,      /* layer */
                                       args[4].s);     /* namespace */
        break;
    default:
        wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "unknown layer_shell opcode: %u", opcode);
        break;
    }
}

static void layer_shell_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &wl_compositor_interface, 4, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_dispatcher(resource, layer_shell_request_handler, NULL, data, NULL);
}

void wjz_layer_shell_init(struct wjz_compositor *comp) {
    struct wjz_layer_shell *lshell = calloc(1, sizeof(*lshell));
    if (!lshell) return;

    lshell->comp = comp;
    wl_list_init(&lshell->surfaces);

    lshell->global = wl_global_create(comp->display, &wl_compositor_interface, 4,
                                       lshell, layer_shell_bind);

    comp->layer_shell_global = lshell->global;
}
