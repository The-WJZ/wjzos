/*
 * WJZOS Compositor — layer_shell.c
 *
 * wlr-layer-shell support: status bars, notifications, overlays.
 * The WJZOS shell (GTK4) uses layer-shell for panel, launcher, etc.
 */

#include "server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ── Layer surface arrangement ── */

static void layer_surface_arrange(struct wjz_layer_surface *ls) {
    struct wlr_layer_surface_v1 *surface = ls->layer_surface;
    struct wlr_output *output = surface->output;
    if (!output) return;

    struct wlr_box full = {0, 0, output->width, output->height};

    /* Exclusive zone: let the layer surface claim its area */
    struct wlr_box usable = full;
    uint32_t anchor = surface->current.anchor;
    int32_t exclusive = surface->current.exclusive_zone;

    if (exclusive > 0) {
        if (anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) {
            usable.y += exclusive;
            usable.height -= exclusive;
        }
        if (anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) {
            usable.height -= exclusive;
        }
        if (anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT) {
            usable.x += exclusive;
            usable.width -= exclusive;
        }
        if (anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT) {
            usable.width -= exclusive;
        }
    }

    /* Set the layer surface geometry */
    wlr_layer_surface_v1_configure(surface, full.width, full.height);
}

/* ── Popup handling ── */

static void layer_popup_commit(struct wl_listener *listener, void *data) {
    /* Popups from layer surfaces — just let wlroots handle them */
}

static void layer_new_popup(struct wl_listener *listener, void *data) {
    struct wjz_layer_surface *ls = wl_container_of(listener, ls, new_popup);
    struct wlr_xdg_popup *popup = data;

    /* wlroots scene graph handles popup rendering automatically */
    fprintf(stderr, "[layer] 新弹出窗口\n");
}

/* ── Layer surface callbacks ── */

static void layer_surface_map(struct wl_listener *listener, void *data) {
    struct wjz_layer_surface *ls = wl_container_of(listener, ls, map);
    layer_surface_arrange(ls);
    fprintf(stderr, "[layer] 映射: layer %d\n",
            ls->layer_surface->current.layer);
}

static void layer_surface_unmap(struct wl_listener *listener, void *data) {
    struct wjz_layer_surface *ls = wl_container_of(listener, ls, unmap);
    fprintf(stderr, "[layer] 取消映射\n");
}

static void layer_surface_destroy(struct wl_listener *listener, void *data) {
    struct wjz_layer_surface *ls = wl_container_of(listener, ls, destroy);

    wl_list_remove(&ls->link);
    wl_list_remove(&ls->map.link);
    wl_list_remove(&ls->unmap.link);
    wl_list_remove(&ls->destroy.link);
    wl_list_remove(&ls->new_popup.link);

    free(ls);
}

/* ── Layer shell new_surface ── */

static void layer_shell_new_surface(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, new_layer_surface);
    struct wlr_layer_surface_v1 *surface = data;
    wjz_layer_surface_create(server, surface);
}

/* ── Public: create layer surface ── */

void wjz_layer_surface_create(struct wjz_server *server,
                               struct wlr_layer_surface_v1 *layer_surface) {
    struct wjz_layer_surface *ls = calloc(1, sizeof(*ls));
    ls->server = server;
    ls->layer_surface = layer_surface;

    /* Create scene tree */
    /* Layer surfaces are organized by layer in the scene graph */
    struct wlr_scene_tree *layer_tree;
    switch (layer_surface->current.layer) {
    case ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND:
        layer_tree = wlr_scene_tree_create(&server->scene->tree);
        break;
    case ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM:
        layer_tree = wlr_scene_tree_create(&server->scene->tree);
        break;
    case ZWLR_LAYER_SHELL_V1_LAYER_TOP:
        layer_tree = wlr_scene_tree_create(&server->scene->tree);
        break;
    case ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY:
        layer_tree = wlr_scene_tree_create(&server->scene->tree);
        break;
    default:
        layer_tree = wlr_scene_tree_create(&server->scene->tree);
        break;
    }

    ls->tree = wlr_scene_layer_surface_v1_create(layer_tree, layer_surface);

    /* Signals */
    wl_signal_add(&layer_surface->events.map, &ls->map);
    ls->map.notify = layer_surface_map;

    wl_signal_add(&layer_surface->events.unmap, &ls->unmap);
    ls->unmap.notify = layer_surface_unmap;

    wl_signal_add(&layer_surface->events.destroy, &ls->destroy);
    ls->destroy.notify = layer_surface_destroy;

    wl_signal_add(&layer_surface->events.new_popup, &ls->new_popup);
    ls->new_popup.notify = layer_new_popup;

    /* Set output if not already set */
    if (!layer_surface->output) {
        struct wjz_output *output;
        if (!wl_list_empty(&server->outputs)) {
            output = wl_container_of(server->outputs.next, output, link);
            layer_surface->output = output->wlr_output;
        }
    }

    fprintf(stderr, "[layer] 新 layer surface: layer=%d anchor=0x%x\n",
            layer_surface->current.layer, layer_surface->current.anchor);
}
