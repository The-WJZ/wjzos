/*
 * WJZOS Compositor — toplevel.c
 *
 * XDG toplevel window management: creation, focus, movement, resize.
 * Integrates with wlr-foreign-toplevel for task switching.
 */

#include "server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <json-glib/json-glib.h>
#include <glib.h>

/* [FIX #9] Forward declarations for functions used before definition */
static gboolean should_float(const char *app_id);
static void load_float_config(struct wjz_toplevel *toplevel);

/* ── Focus ── */

void wjz_toplevel_focus(struct wjz_toplevel *toplevel) {
    struct wjz_server *server = toplevel->server;
    struct wlr_seat *seat = server->seat;

    /* Deactivate previous focused surface */
    struct wlr_surface *prev_surface = seat->keyboard_state.focused_surface;
    if (prev_surface) {
        struct wlr_xdg_toplevel *prev_xdg =
            wlr_xdg_toplevel_try_from_wlr_surface(prev_surface);
        if (prev_xdg) {
            wlr_xdg_toplevel_set_activated(prev_xdg, false);
            /* Update foreign toplevel */
            struct wjz_toplevel *prev;
            wl_list_for_each(prev, &server->toplevels, link) {
                if (prev->xdg_toplevel == prev_xdg && prev->foreign_handle) {
                    wlr_foreign_toplevel_handle_v1_set_activated(prev->foreign_handle, false);
                    break;
                }
            }
        }
    }

    /* Activate new */
    wlr_xdg_toplevel_set_activated(toplevel->xdg_toplevel, true);
    if (toplevel->foreign_handle)
        wlr_foreign_toplevel_handle_v1_set_activated(toplevel->foreign_handle, true);

    /* Raise to top of scene */
    wlr_scene_node_raise_to_top(&toplevel->scene_tree->node);

    /* Set keyboard focus */
    struct wlr_keyboard *kb = wlr_seat_get_keyboard(seat);
    if (kb) {
        wlr_seat_keyboard_notify_enter(seat,
            toplevel->xdg_toplevel->base->surface,
            kb->keycodes, kb->num_keycodes, &kb->modifiers);
    }
}

/* ── Hit test ── */

struct wjz_toplevel *wjz_toplevel_at(struct wjz_server *server,
                                       double lx, double ly) {
    struct wlr_scene_node *node = wlr_scene_node_at(
        &server->scene->tree.node, lx, ly, NULL);
    if (!node || node->type != WLR_SCENE_NODE_BUFFER)
        return NULL;

    struct wlr_scene_buffer *buffer = wlr_scene_buffer_from_node(node);
    struct wlr_scene_surface *surface = wlr_scene_surface_try_from_buffer(buffer);
    if (!surface)
        return NULL;

    /* Walk up to find the toplevel tree */
    struct wlr_scene_tree *tree = node->parent;
    while (tree) {
        struct wjz_toplevel *t;
        wl_list_for_each(t, &server->toplevels, link) {
            if (t->scene_tree == tree)
                return t;
        }
        tree = tree->node.parent;
    }
    return NULL;
}

/* ── Toplevel callbacks ── */

static void toplevel_map(struct wl_listener *listener, void *data) {
    struct wjz_toplevel *toplevel = wl_container_of(listener, toplevel, map);
    wl_list_insert(&toplevel->server->toplevels, &toplevel->link);

    /* 检测是否为悬浮窗应用 */
    const char *app_id = toplevel->xdg_toplevel->app_id;
    toplevel->is_floating = should_float(app_id);
    toplevel->is_windows_app = (app_id && (
        g_str_has_prefix(app_id, "wine-") ||
        g_str_has_suffix(app_id, ".exe") ||
        strstr(app_id, "wine") != NULL));

    if (toplevel->is_floating) {
        /* 加载悬浮窗尺寸配置 */
        load_float_config(toplevel);

        /* 应用悬浮窗大小 (居中显示) */
        /* [FIX] 安全获取输出尺寸，避免 NULL 解引用 */
        int screen_w = 1920, screen_h = 1080;  /* 默认值，运行时由 DRM 动态覆盖 */
        struct wjz_output *wout;
        if (!wl_list_empty(&toplevel->server->outputs)) {
            wout = wl_container_of(toplevel->server->outputs.next, wout, link);
            if (wout->wlr_output) {
                screen_w = wout->wlr_output->width;
                screen_h = wout->wlr_output->height;
            }
        }

        /* 计算居中位置 */
        toplevel->float_x = (screen_w - toplevel->float_width) / 2;
        toplevel->float_y = (screen_h - toplevel->float_height) / 2;
        if (toplevel->float_x < 0) toplevel->float_x = 0;
        if (toplevel->float_y < 0) toplevel->float_y = 0;

        /* 设置悬浮窗大小 (不全屏) */
        wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel,
            toplevel->float_width, toplevel->float_height);
        wlr_xdg_toplevel_set_maximized(toplevel->xdg_toplevel, false);
        wlr_xdg_toplevel_set_fullscreen(toplevel->xdg_toplevel, false);

        fprintf(stderr, "[toplevel] 悬浮窗映射: %s (%dx%d at %d,%d)%s\n",
            app_id ?: "(null)",
            toplevel->float_width, toplevel->float_height,
            toplevel->float_x, toplevel->float_y,
            toplevel->is_windows_app ? " [Windows App]" : "");
    } else {
        /* 普通应用：全屏 */
        wlr_xdg_toplevel_set_fullscreen(toplevel->xdg_toplevel, true);
        fprintf(stderr, "[toplevel] 全屏映射: %s\n", app_id ?: "(null)");
    }

    wjz_toplevel_focus(toplevel);
}

static void toplevel_unmap(struct wl_listener *listener, void *data) {
    struct wjz_toplevel *toplevel = wl_container_of(listener, toplevel, unmap);
    wl_list_remove(&toplevel->link);
    wl_list_init(&toplevel->link);
}

static void toplevel_destroy(struct wl_listener *listener, void *data) {
    struct wjz_toplevel *toplevel = wl_container_of(listener, toplevel, destroy);

    wl_list_remove(&toplevel->link);
    wl_list_remove(&toplevel->map.link);
    wl_list_remove(&toplevel->unmap.link);
    wl_list_remove(&toplevel->destroy.link);
    wl_list_remove(&toplevel->request_move.link);
    wl_list_remove(&toplevel->request_resize.link);
    wl_list_remove(&toplevel->request_fullscreen.link);
    wl_list_remove(&toplevel->request_maximize.link);
    wl_list_remove(&toplevel->set_title.link);
    wl_list_remove(&toplevel->set_app_id.link);

    if (toplevel->foreign_handle)
        wlr_foreign_toplevel_handle_v1_destroy(toplevel->foreign_handle);

    free(toplevel);
}

/* ── Interactive move/resize ── */

/* ── 判断是否为悬浮窗应用 ── */
static gboolean should_float(const char *app_id) {
    if (!app_id) return FALSE;

    /* Windows (Wine) 应用一律悬浮窗 */
    if (g_str_has_prefix(app_id, "wine-") ||
        g_str_has_suffix(app_id, ".exe") ||
        strstr(app_id, "wine") != NULL ||
        strstr(app_id, "Wine") != NULL)
        return TRUE;

    /* 已知悬浮窗应用 */
    static const char *floating_apps[] = {
        "class-land", "classland",  /* 课表软件 */
        "calculator", "calc",
        "mini-app", "floating-",
        "popup-", "overlay-",
        NULL
    };
    for (int i = 0; floating_apps[i]; i++) {
        if (g_str_has_prefix(app_id, floating_apps[i]) ||
            strstr(app_id, floating_apps[i]) != NULL)
            return TRUE;
    }

    return FALSE;
}

/* ── 加载悬浮窗尺寸配置 ── */
static void load_float_config(struct wjz_toplevel *toplevel) {
    const char *app_id = toplevel->xdg_toplevel->app_id;
    if (!app_id) return;

    gchar *content = NULL;
    gsize len = 0;
    JsonParser *p = json_parser_new();
    if (g_file_get_contents("/opt/wjzos/config/floating-windows.json",
            &content, &len, NULL) &&
        json_parser_load_from_data(p, content, len, NULL)) {
        JsonObject *root = json_node_get_object(json_parser_get_root(p));

        /* 检查应用专属配置 */
        if (json_object_has_member(root, "apps")) {
            JsonObject *apps = json_object_get_object_member(root, "apps");
            if (json_object_has_member(apps, app_id)) {
                JsonObject *cfg = json_object_get_object_member(apps, app_id);
                if (json_object_has_member(cfg, "width"))
                    toplevel->float_width = json_object_get_int_member(cfg, "width");
                if (json_object_has_member(cfg, "height"))
                    toplevel->float_height = json_object_get_int_member(cfg, "height");
            }
        }

        /* 使用默认屏幕尺寸 */
        /* [FIX] 嵌套 JSON 键：先取 screen 子对象，再取 default_width/height */
        if (toplevel->float_width == 0) {
            if (json_object_has_member(root, "screen")) {
                JsonObject *screen = json_object_get_object_member(root, "screen");
                if (screen && json_object_has_member(screen, "default_width"))
                    toplevel->float_width = json_object_get_int_member(screen, "default_width");
            }
            if (toplevel->float_width == 0)
                toplevel->float_width = 600;  /* 默认悬浮窗宽度 */
        }
        if (toplevel->float_height == 0) {
            if (json_object_has_member(root, "screen")) {
                JsonObject *screen = json_object_get_object_member(root, "screen");
                if (screen && json_object_has_member(screen, "default_height"))
                    toplevel->float_height = json_object_get_int_member(screen, "default_height");
            }
            if (toplevel->float_height == 0)
                toplevel->float_height = 450;  /* 默认悬浮窗高度 */
        }
    }
    g_free(content);
    g_object_unref(p);
}

static void toplevel_request_move(struct wl_listener *listener, void *data) {
    struct wjz_toplevel *toplevel = wl_container_of(listener, toplevel, request_move);
    if (toplevel->is_floating) {
        /* 悬浮窗允许移动 */
        fprintf(stderr, "[toplevel] 悬浮窗移动: %s\n",
            toplevel->xdg_toplevel->app_id ?: "(null)");
        /* 实际移动逻辑由输入事件处理 */
    } else {
        fprintf(stderr, "[toplevel] 移动请求被忽略 (全屏模式)\n");
    }
}

static void toplevel_request_resize(struct wl_listener *listener, void *data) {
    struct wjz_toplevel *toplevel = wl_container_of(listener, toplevel, request_resize);
    if (toplevel->is_floating) {
        /* 悬浮窗允许调整大小 */
        fprintf(stderr, "[toplevel] 悬浮窗调整大小: %s\n",
            toplevel->xdg_toplevel->app_id ?: "(null)");
    } else {
        fprintf(stderr, "[toplevel] 调整大小请求被忽略 (全屏模式)\n");
    }
}

static void toplevel_request_fullscreen(struct wl_listener *listener, void *data) {
    struct wjz_toplevel *toplevel = wl_container_of(listener, toplevel, request_fullscreen);
    if (toplevel->is_floating) {
        /* 悬浮窗请求全屏 → 切换到全屏模式 */
        toplevel->is_floating = FALSE;
        wlr_xdg_toplevel_set_fullscreen(toplevel->xdg_toplevel, true);
        fprintf(stderr, "[toplevel] 悬浮窗切换全屏: %s\n",
            toplevel->xdg_toplevel->app_id ?: "(null)");
    } else {
        wlr_xdg_toplevel_set_fullscreen(toplevel->xdg_toplevel, true);
    }
    if (toplevel->foreign_handle)
        wlr_foreign_toplevel_handle_v1_set_fullscreen(toplevel->foreign_handle, true);
}

static void toplevel_request_maximize(struct wl_listener *listener, void *data) {
    struct wjz_toplevel *toplevel = wl_container_of(listener, toplevel, request_maximize);
    if (toplevel->is_floating) {
        /* 悬浮窗请求最大化 → 切换到全屏 */
        toplevel->is_floating = FALSE;
        wlr_xdg_toplevel_set_fullscreen(toplevel->xdg_toplevel, true);
        fprintf(stderr, "[toplevel] 悬浮窗切换全屏: %s\n",
            toplevel->xdg_toplevel->app_id ?: "(null)");
    } else {
        wlr_xdg_toplevel_set_maximized(toplevel->xdg_toplevel, true);
    }
    if (toplevel->foreign_handle)
        wlr_foreign_toplevel_handle_v1_set_maximized(toplevel->foreign_handle, true);
}

static void toplevel_set_title(struct wl_listener *listener, void *data) {
    struct wjz_toplevel *toplevel = wl_container_of(listener, toplevel, set_title);
    if (toplevel->foreign_handle)
        wlr_foreign_toplevel_handle_v1_set_title(toplevel->foreign_handle,
            toplevel->xdg_toplevel->title ?: "");
}

static void toplevel_set_app_id(struct wl_listener *listener, void *data) {
    struct wjz_toplevel *toplevel = wl_container_of(listener, toplevel, set_app_id);
    if (toplevel->foreign_handle)
        wlr_foreign_toplevel_handle_v1_set_app_id(toplevel->foreign_handle,
            toplevel->xdg_toplevel->app_id ?: "");
}

/* ── Public: create toplevel ── */

void wjz_toplevel_create(struct wjz_server *server,
                          struct wlr_xdg_toplevel *xdg_toplevel) {
    struct wjz_toplevel *toplevel = calloc(1, sizeof(*toplevel));
    toplevel->server = server;
    toplevel->xdg_toplevel = xdg_toplevel;

    /* Create scene tree for this toplevel */
    toplevel->scene_tree = wlr_scene_xdg_surface_create(
        &server->scene->tree, xdg_toplevel->base);

    /* Foreign toplevel handle (for task switcher) */
    toplevel->foreign_handle = wlr_foreign_toplevel_handle_v1_create(
        server->foreign_toplevel_mgr);
    if (toplevel->foreign_handle) {
        wlr_foreign_toplevel_handle_v1_set_title(toplevel->foreign_handle,
            xdg_toplevel->title ?: "窗口");
        wlr_foreign_toplevel_handle_v1_set_app_id(toplevel->foreign_handle,
            xdg_toplevel->app_id ?: "");
    }

    /* Signals */
    wl_signal_add(&xdg_toplevel->base->events.map, &toplevel->map);
    toplevel->map.notify = toplevel_map;

    wl_signal_add(&xdg_toplevel->base->events.unmap, &toplevel->unmap);
    toplevel->unmap.notify = toplevel_unmap;

    wl_signal_add(&xdg_toplevel->base->events.destroy, &toplevel->destroy);
    toplevel->destroy.notify = toplevel_destroy;

    wl_signal_add(&xdg_toplevel->events.request_move, &toplevel->request_move);
    toplevel->request_move.notify = toplevel_request_move;

    wl_signal_add(&xdg_toplevel->events.request_resize, &toplevel->request_resize);
    toplevel->request_resize.notify = toplevel_request_resize;

    wl_signal_add(&xdg_toplevel->events.request_fullscreen, &toplevel->request_fullscreen);
    toplevel->request_fullscreen.notify = toplevel_request_fullscreen;

    wl_signal_add(&xdg_toplevel->events.request_maximize, &toplevel->request_maximize);
    toplevel->request_maximize.notify = toplevel_request_maximize;

    wl_signal_add(&xdg_toplevel->events.set_title, &toplevel->set_title);
    toplevel->set_title.notify = toplevel_set_title;

    wl_signal_add(&xdg_toplevel->events.set_app_id, &toplevel->set_app_id);
    toplevel->set_app_id.notify = toplevel_set_app_id;

    fprintf(stderr, "[toplevel] 创建: %s\n", xdg_toplevel->app_id ?: "(pending)");
}
