/*
 * WJZOS Compositor — server.c
 *
 * Core compositor initialization, main loop, and teardown.
 * Sets up wlroots backends, protocols, scene graph, and event dispatch.
 */

#include "server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <assert.h>

#include <json-glib/json-glib.h>

/* ── Config loading ── */

static void server_load_config(struct wjz_server *server) {
    server->touch_border_threshold = 40.0;
    server->tap_to_click = 1;
    server->pointer_accel = 0.3;
    server->cursor_size = 24.0;

    if (!server->config_path || access(server->config_path, R_OK) != 0)
        return;

    gchar *data = NULL; gsize len = 0;
    GError *err = NULL;
    if (!g_file_get_contents(server->config_path, &data, &len, &err)) {
        if (err) { fprintf(stderr, "[config] %s\n", err->message); g_error_free(err); }
        return;
    }

    JsonParser *parser = json_parser_new();
    if (!json_parser_load_from_data(parser, data, len, &err)) {
        if (err) { fprintf(stderr, "[config] parse: %s\n", err->message); g_error_free(err); }
        g_free(data); g_object_unref(parser);
        return;
    }

    JsonObject *root = json_node_get_object(json_parser_get_root(parser));

    if (json_object_has_member(root, "touch_border_threshold"))
        server->touch_border_threshold = json_object_get_double_member(root, "touch_border_threshold");
    if (json_object_has_member(root, "tap_to_click"))
        server->tap_to_click = json_object_get_boolean_member(root, "tap_to_click");
    if (json_object_has_member(root, "pointer_accel"))
        server->pointer_accel = json_object_get_double_member(root, "pointer_accel");
    if (json_object_has_member(root, "cursor_size"))
        server->cursor_size = json_object_get_double_member(root, "cursor_size");

    g_free(data);
    g_object_unref(parser);
    fprintf(stderr, "[config] 已加载 %s\n", server->config_path);
}

/* ── Signal wrappers ── */

static void server_new_output(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, new_output);
    struct wlr_output *output = data;
    wjz_output_create(server, output);
}

/* ── Protocol callbacks ── */

static void server_new_xdg_toplevel(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, new_xdg_toplevel);
    struct wlr_xdg_toplevel *toplevel = data;
    wjz_toplevel_create(server, toplevel);
}

static void server_new_layer_surface(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, new_layer_surface);
    struct wlr_layer_surface_v1 *surface = data;
    wjz_layer_surface_create(server, surface);
}

static void server_new_toplevel_decoration(struct wl_listener *listener, void *data) {
    struct wlr_xdg_toplevel_decoration_v1 *deco = data;
    wlr_xdg_toplevel_decoration_v1_set_mode(deco,
        WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

/* ── Init / Run / Fini ── */

int wjz_server_init(struct wjz_server *server) {
    server_load_config(server);

    /* Wayland display */
    server->wl_display = wl_display_create();
    server->wl_event_loop = wl_display_get_event_loop(server->wl_display);

    /* wlroots backend (DRM → Wayland → X11 fallback) */
    server->backend = wlr_backend_autocreate(server->wl_event_loop, NULL);
    if (!server->backend) {
        fprintf(stderr, "[compositor] 无法创建后端\n");
        return -1;
    }

    /* Renderer */
    server->renderer = wlr_renderer_autocreate(server->backend);
    if (!server->renderer) {
        fprintf(stderr, "[compositor] 无法创建渲染器\n");
        return -1;
    }
    wlr_renderer_init_wl_display(server->renderer, server->wl_display);

    /* Allocator */
    server->allocator = wlr_allocator_autocreate(server->backend, server->renderer);
    if (!server->allocator) {
        fprintf(stderr, "[compositor] 无法创建分配器\n");
        return -1;
    }

    /* Compositor & subcompositor */
    wlr_compositor_create(server->wl_display, 5, server->renderer);
    wlr_subcompositor_create(server->wl_display);

    /* Data device (clipboard) */
    server->data_device = wlr_data_device_manager_create(server->wl_display);
    server->primary_selection = wlr_primary_selection_v1_device_manager_create(server->wl_display);

    /* Output layout */
    server->output_layout = wlr_output_layout_create(server->wl_display);

    /* Scene graph */
    server->scene = wlr_scene_create();
    server->scene_layout = wlr_scene_attach_output_layout(server->scene, server->output_layout);

    /* Output management */
    wlr_xdg_output_manager_v1_create(server->wl_display, server->output_layout);

    /* Protocols */
    server->xdg_shell = wlr_xdg_shell_create(server->wl_display, 3);
    server->layer_shell = wlr_layer_shell_v1_create(server->wl_display, 4);
    server->foreign_toplevel_mgr = wlr_foreign_toplevel_manager_v1_create(server->wl_display);
    server->xdg_activation = wlr_xdg_activation_v1_create(server->wl_display);
    server->idle_notifier = wlr_idle_notifier_v1_create(server->wl_display);
    server->idle_inhibit = wlr_idle_inhibit_manager_v1_create(server->wl_display);
    server->presentation = wlr_presentation_create(server->wl_display, server->backend);
    server->gamma_control = wlr_gamma_control_manager_v1_create(server->wl_display);
    server->screencopy = wlr_screencopy_manager_v1_create(server->wl_display);
    server->viewporter = wlr_viewporter_create(server->wl_display);
    server->frac_scale = wlr_fractional_scale_manager_v1_create(server->wl_display, 1);

    /* XDG decoration */
    server->xdeco_mgr = wlr_xdg_decoration_manager_v1_create(server->wl_display);
    wl_signal_add(&server->xdeco_mgr->events.new_toplevel_decoration, &server->new_toplevel_decoration);
    server->new_toplevel_decoration.notify = server_new_toplevel_decoration;

    /* DRM lease / DRM */
    wlr_drm_create(server->wl_display, server->renderer);

    /* Cursor */
    server->cursor = wlr_cursor_create();
    wlr_cursor_attach_output_layout(server->cursor, server->output_layout);

    server->cursor_mgr = wlr_xcursor_manager_create(NULL, server->cursor_size);
    if (wlr_xcursor_manager_load(server->cursor_mgr, 1.0) != 0) {
        fprintf(stderr, "[compositor] 警告: 无法加载 X 光标主题\n");
    }

    /* Seat */
    server->seat = wlr_seat_create(server->wl_display, "seat0");

    /* Lists */
    wl_list_init(&server->outputs);
    wl_list_init(&server->toplevels);
    wl_list_init(&server->keyboards);
    wl_list_init(&server->touch_points);

    /* Input signals */
    wjz_input_init(server);

    /* XDG toplevel signal */
    wl_signal_add(&server->xdg_shell->events.new_toplevel, &server->new_xdg_toplevel);
    server->new_xdg_toplevel.notify = server_new_xdg_toplevel;

    /* Layer shell signal */
    wl_signal_add(&server->layer_shell->events.new_surface, &server->new_layer_surface);
    server->new_layer_surface.notify = server_new_layer_surface;

    /* Output signal */
    wl_signal_add(&server->backend->events.new_output, &server->new_output);
    server->new_output.notify = server_new_output;

    /* Input device signal — handled in wjz_input_init() */

    /* Gesture engine */
    wjz_gesture_init(server);

    /* Wayland socket */
    const char *socket = wl_display_add_socket_auto(server->wl_display);
    if (!socket) {
        fprintf(stderr, "[compositor] 无法创建 Wayland socket\n");
        return -1;
    }
    setenv("WAYLAND_DISPLAY", socket, 1);

    /* Start backend */
    if (!wlr_backend_start(server->backend)) {
        fprintf(stderr, "[compositor] 后端启动失败\n");
        return -1;
    }

    fprintf(stderr, "[compositor] 初始化完成 (socket: %s)\n", socket);
    return 0;
}

void wjz_server_run(struct wjz_server *server) {
    wl_display_run(server->wl_display);
}

void wjz_server_fini(struct wjz_server *server) {
    /* Destroy all toplevels */
    struct wjz_toplevel *t, *t_tmp;
    wl_list_for_each_safe(t, t_tmp, &server->toplevels, link) {
        wl_list_remove(&t->link);
        free(t);
    }

    /* Destroy outputs */
    struct wjz_output *o, *o_tmp;
    wl_list_for_each_safe(o, o_tmp, &server->outputs, link) {
        wl_list_remove(&o->link);
        free(o);
    }

    /* Destroy keyboards */
    struct wjz_keyboard *k, *k_tmp;
    wl_list_for_each_safe(k, k_tmp, &server->keyboards, link) {
        wl_list_remove(&k->link);
        free(k);
    }

    /* Touch points */
    struct wjz_touch_point *tp, *tp_tmp;
    wl_list_for_each_safe(tp, tp_tmp, &server->touch_points, link) {
        wl_list_remove(&tp->link);
        free(tp);
    }

    wlr_scene_node_destroy(&server->scene->tree.node);
    wl_display_destroy(server->wl_display);
}
