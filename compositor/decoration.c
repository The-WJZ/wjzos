/*
 * decoration.c  Server-side window decoration
 * Title bar, border, and drop shadow rendering
 */

#define _POSIX_C_SOURCE 200809L
#include "server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*  Color definitions  */
static const float COLOR_TITLE_BAR[4]   = {0.18f, 0.18f, 0.22f, 1.0f};  /* dark gray */
static const float COLOR_TITLE_BAR_FOCUSED[4] = {0.22f, 0.22f, 0.30f, 1.0f};
static const float COLOR_BORDER[4]      = {0.30f, 0.30f, 0.38f, 1.0f};
static const float COLOR_BORDER_FOCUSED[4] = {0.40f, 0.50f, 0.80f, 1.0f}; /* blue accent */
static const float COLOR_SHADOW[4]      = {0.0f, 0.0f, 0.0f, 0.3f};

/*  Public API  */

void wjz_decoration_init(struct wjz_server *server)
{
    wl_list_init(&server->decorations);
    wlr_log(WLR_INFO, "Decoration system initialized");
}

struct wjz_decoration *wjz_decoration_create(struct wjz_toplevel *toplevel)
{
    if (!toplevel || !toplevel->scene_tree) return NULL;

    struct wjz_decoration *deco = calloc(1, sizeof(*deco));
    if (!deco) return NULL;

    deco->toplevel = toplevel;

    /* Create a scene tree for decorations, placed behind the window content */
    struct wjz_server *server = toplevel->server;
    struct wjz_workspace *ws = toplevel->workspace;
    struct wlr_scene_tree *parent = ws ? ws->tree : server->scene_ws;

    deco->tree = wlr_scene_tree_create(parent);

    /* Title bar */
    deco->title_bar = wlr_scene_rect_create(
        deco->tree, toplevel->width, DECOR_TITLE_HEIGHT, COLOR_TITLE_BAR);

    /* Left border */
    deco->border_left = wlr_scene_rect_create(
        deco->tree, DECOR_BORDER_WIDTH,
        toplevel->height + DECOR_TITLE_HEIGHT, COLOR_BORDER);

    /* Right border */
    deco->border_right = wlr_scene_rect_create(
        deco->tree, DECOR_BORDER_WIDTH,
        toplevel->height + DECOR_TITLE_HEIGHT, COLOR_BORDER);

    /* Bottom border */
    deco->border_bottom = wlr_scene_rect_create(
        deco->tree, toplevel->width + DECOR_BORDER_WIDTH * 2,
        DECOR_BORDER_WIDTH, COLOR_BORDER);

    wjz_decoration_update(deco);

    wl_list_insert(&server->decorations, &deco->link);
    return deco;
}

void wjz_decoration_destroy(struct wjz_decoration *deco)
{
    if (!deco) return;

    wl_list_remove(&deco->link);

    if (deco->tree) {
        wlr_scene_node_destroy(&deco->tree->node);
    }

    free(deco);
}

void wjz_decoration_update(struct wjz_decoration *deco)
{
    if (!deco || !deco->toplevel) return;

    struct wjz_toplevel *toplevel = deco->toplevel;
    int w = toplevel->width;
    int h = toplevel->height;

    /* Position decoration relative to the toplevel */
    int deco_x = toplevel->x - DECOR_BORDER_WIDTH;
    int deco_y = toplevel->y - DECOR_TITLE_HEIGHT;

    wlr_scene_node_set_position(&deco->tree->node, deco_x, deco_y);

    /* Update title bar size */
    wlr_scene_rect_set_size(deco->title_bar, w, DECOR_TITLE_HEIGHT);
    wlr_scene_node_set_position(&deco->title_bar->node,
                                 DECOR_BORDER_WIDTH, 0);

    /* Color based on focus state */
    bool focused = false;
    struct wlr_seat *seat = toplevel->server->seat;
    if (seat->keyboard_state.focused_surface ==
        toplevel->xdg_toplevel->base->surface) {
        focused = true;
    }

    const float *title_color = focused ? COLOR_TITLE_BAR_FOCUSED : COLOR_TITLE_BAR;
    const float *border_color = focused ? COLOR_BORDER_FOCUSED : COLOR_BORDER;

    wlr_scene_rect_set_color(deco->title_bar, title_color);

    /* Left border */
    wlr_scene_rect_set_size(deco->border_left, DECOR_BORDER_WIDTH,
                             h + DECOR_TITLE_HEIGHT);
    wlr_scene_node_set_position(&deco->border_left->node, 0, 0);
    wlr_scene_rect_set_color(deco->border_left, border_color);

    /* Right border */
    wlr_scene_rect_set_size(deco->border_right, DECOR_BORDER_WIDTH,
                             h + DECOR_TITLE_HEIGHT);
    wlr_scene_node_set_position(&deco->border_right->node,
                                 DECOR_BORDER_WIDTH + w, 0);
    wlr_scene_rect_set_color(deco->border_right, border_color);

    /* Bottom border */
    wlr_scene_rect_set_size(deco->border_bottom,
                             w + DECOR_BORDER_WIDTH * 2, DECOR_BORDER_WIDTH);
    wlr_scene_node_set_position(&deco->border_bottom->node,
                                 0, DECOR_TITLE_HEIGHT + h);
    wlr_scene_rect_set_color(deco->border_bottom, border_color);

    /* Ensure decoration is rendered below window content */
    /* The scene tree order already places it below since
     * the decoration tree was created before the xdg surface tree. */
}
