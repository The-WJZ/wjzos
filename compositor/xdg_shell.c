/*
 * xdg_shell.c  XDG Shell protocol implementation
 * Window management: map/unmap, move/resize, maximize/minimize/fullscreen
 */

#define _POSIX_C_SOURCE 200809L
#include "server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/*  Helpers  */

static void toplevel_update_geometry(struct wjz_toplevel *toplevel)
{
    struct wlr_xdg_toplevel *xdg_toplevel = toplevel->xdg_toplevel;
    struct wlr_xdg_toplevel_state *state = &xdg_toplevel->current;

    toplevel->width = state->width > 0 ? state->width : 800;
    toplevel->height = state->height > 0 ? state->height : 600;

    if (toplevel->decoration) {
        wjz_decoration_update(toplevel->decoration);
    }
}

static void toplevel_send_configure(struct wjz_toplevel *toplevel)
{
    struct wlr_xdg_toplevel *xdg_toplevel = toplevel->xdg_toplevel;

    struct wlr_xdg_toplevel_configure conf = {0};
    conf.width = toplevel->width;
    conf.height = toplevel->height;
    conf.bounds.width = 0;
    conf.bounds.height = 0;
    conf.maximized = toplevel->maximized;
    conf.fullscreen = toplevel->fullscreen;
    conf.resizing = false;
    conf.tiled = 0;

    wlr_xdg_toplevel_set_size(xdg_toplevel, conf.width, conf.height);
    wlr_xdg_toplevel_set_maximized(xdg_toplevel, toplevel->maximized);
    wlr_xdg_toplevel_set_fullscreen(xdg_toplevel, toplevel->fullscreen);
}

/*  Event handlers  */

static void handle_toplevel_map(struct wl_listener *listener, void *data)
{
    struct wjz_toplevel *toplevel =
        wl_container_of(listener, toplevel, map);

    toplevel->mapped = true;

    /* Add to current workspace if not already assigned */
    if (!toplevel->workspace) {
        struct wjz_server *server = toplevel->server;
        struct wjz_workspace *ws = server->workspaces[server->current_workspace];
        if (ws) {
            toplevel->workspace = ws;
            wl_list_insert(&ws->toplevels, &toplevel->ws_link);
            /* Reparent scene tree into workspace */
            if (toplevel->scene_tree && ws->tree) {
                wlr_scene_node_reparent(&toplevel->scene_tree->node,
                                        &ws->tree->node);
            }
        }
    }

    /* Position at center of output if no position set */
    if (toplevel->x == 0 && toplevel->y == 0) {
        struct wlr_output *output = NULL;
        if (!wl_list_empty(&toplevel->server->outputs)) {
            struct wjz_output *wo;
            wl_list_for_each(wo, &toplevel->server->outputs, link) {
                output = wo->wlr_output;
                break;
            }
        }
        if (output) {
            int ow, oh;
            wlr_output_effective_resolution(output, &ow, &oh);
            toplevel->x = (ow - toplevel->width) / 2;
            toplevel->y = (oh - toplevel->height) / 2;
            if (toplevel->x < 0) toplevel->x = 0;
            if (toplevel->y < 0) toplevel->y = 0;
        }
    }

    wlr_scene_node_set_position(&toplevel->scene_tree->node,
                                 toplevel->x, toplevel->y);

    /* Create decoration */
    if (!toplevel->decoration) {
        toplevel->decoration = wjz_decoration_create(toplevel);
    }

    /* Focus the new window */
    wjz_toplevel_focus(toplevel);

    /* Play open animation */
    wjz_animation_start_window_open(toplevel);
}

static void handle_toplevel_unmap(struct wl_listener *listener, void *data)
{
    struct wjz_toplevel *toplevel =
        wl_container_of(listener, toplevel, unmap);

    toplevel->mapped = false;

    /* If this was the focused surface, refocus */
    struct wjz_server *server = toplevel->server;
    struct wlr_surface *focused =
        server->seat->keyboard_state.focused_surface;
    if (focused &&
        focused == toplevel->xdg_toplevel->base->surface) {
        /* Find next toplevel to focus */
        struct wjz_toplevel *next = NULL;
        struct wjz_workspace *ws = server->workspaces[server->current_workspace];
        if (ws) {
            struct wjz_toplevel *wt;
            wl_list_for_each(wt, &ws->toplevels, ws_link) {
                if (wt != toplevel && wt->mapped && !wt->minimized) {
                    next = wt;
                    break;
                }
            }
        }
        if (next) {
            wjz_toplevel_focus(next);
        } else {
            wlr_seat_keyboard_clear_focus(server->seat);
        }
    }
}

static void handle_toplevel_destroy(struct wl_listener *listener, void *data)
{
    struct wjz_toplevel *toplevel =
        wl_container_of(listener, toplevel, destroy);

    /* Destroy decoration */
    if (toplevel->decoration) {
        wjz_decoration_destroy(toplevel->decoration);
        toplevel->decoration = NULL;
    }

    /* Cancel animation */
    if (toplevel->animation) {
        wjz_animation_cancel(toplevel->animation);
        toplevel->animation = NULL;
    }

    /* Remove from lists */
    wl_list_remove(&toplevel->link);
    wl_list_remove(&toplevel->ws_link);
    wl_list_remove(&toplevel->map.link);
    wl_list_remove(&toplevel->unmap.link);
    wl_list_remove(&toplevel->destroy.link);
    wl_list_remove(&toplevel->request_move.link);
    wl_list_remove(&toplevel->request_resize.link);
    wl_list_remove(&toplevel->request_maximize.link);
    wl_list_remove(&toplevel->request_fullscreen.link);
    wl_list_remove(&toplevel->request_minimize.link);
    wl_list_remove(&toplevel->set_title.link);
    wl_list_remove(&toplevel->ack_configure.link);

    free(toplevel);
}

static void handle_request_move(struct wl_listener *listener, void *data)
{
    struct wjz_toplevel *toplevel =
        wl_container_of(listener, toplevel, request_move);
    /* Interactive move is handled by cursor logic in input.c
     * For now, acknowledge the request */
    wlr_log(WLR_DEBUG, "Toplevel move requested");
}

static void handle_request_resize(struct wl_listener *listener, void *data)
{
    struct wjz_toplevel *toplevel =
        wl_container_of(listener, toplevel, request_resize);
    struct wlr_xdg_toplevel_resize_event *event = data;
    wlr_log(WLR_DEBUG, "Toplevel resize requested: edges=%u", event->edges);
}

static void handle_request_maximize(struct wl_listener *listener, void *data)
{
    struct wjz_toplevel *toplevel =
        wl_container_of(listener, toplevel, request_maximize);

    if (toplevel->maximized) {
        /* Unmaximize: restore saved geometry */
        toplevel->maximized = false;
        toplevel->x = toplevel->saved_x;
        toplevel->y = toplevel->saved_y;
        toplevel->width = toplevel->saved_w;
        toplevel->height = toplevel->saved_h;
    } else {
        /* Maximize: save current geometry, fill output */
        toplevel->maximized = true;
        toplevel->saved_x = toplevel->x;
        toplevel->saved_y = toplevel->y;
        toplevel->saved_w = toplevel->width;
        toplevel->saved_h = toplevel->height;

        struct wlr_output *output = NULL;
        if (!wl_list_empty(&toplevel->server->outputs)) {
            struct wjz_output *wo;
            wl_list_for_each(wo, &toplevel->server->outputs, link) {
                output = wo->wlr_output;
                break;
            }
        }
        if (output) {
            int ow, oh;
            wlr_output_effective_resolution(output, &ow, &oh);
            toplevel->x = 0;
            toplevel->y = 0;
            toplevel->width = ow;
            toplevel->height = oh;
        }
    }

    wlr_scene_node_set_position(&toplevel->scene_tree->node,
                                 toplevel->x, toplevel->y);
    toplevel_send_configure(toplevel);
}

static void handle_request_fullscreen(struct wl_listener *listener, void *data)
{
    struct wjz_toplevel *toplevel =
        wl_container_of(listener, toplevel, request_fullscreen);

    if (toplevel->fullscreen) {
        toplevel->fullscreen = false;
        toplevel->x = toplevel->saved_x;
        toplevel->y = toplevel->saved_y;
        toplevel->width = toplevel->saved_w;
        toplevel->height = toplevel->saved_h;
    } else {
        toplevel->fullscreen = true;
        toplevel->saved_x = toplevel->x;
        toplevel->saved_y = toplevel->y;
        toplevel->saved_w = toplevel->width;
        toplevel->saved_h = toplevel->height;

        struct wlr_output *output = NULL;
        if (!wl_list_empty(&toplevel->server->outputs)) {
            struct wjz_output *wo;
            wl_list_for_each(wo, &toplevel->server->outputs, link) {
                output = wo->wlr_output;
                break;
            }
        }
        if (output) {
            int ow, oh;
            wlr_output_effective_resolution(output, &ow, &oh);
            toplevel->x = 0;
            toplevel->y = 0;
            toplevel->width = ow;
            toplevel->height = oh;
        }
    }

    /* Hide decorations in fullscreen */
    if (toplevel->decoration && toplevel->decoration->tree) {
        wlr_scene_node_set_enabled(
            &toplevel->decoration->tree->node, !toplevel->fullscreen);
    }

    wlr_scene_node_set_position(&toplevel->scene_tree->node,
                                 toplevel->x, toplevel->y);
    toplevel_send_configure(toplevel);
}

static void handle_request_minimize(struct wl_listener *listener, void *data)
{
    struct wjz_toplevel *toplevel =
        wl_container_of(listener, toplevel, request_minimize);

    toplevel->minimized = true;
    wlr_scene_node_set_enabled(&toplevel->scene_tree->node, false);

    if (toplevel->decoration && toplevel->decoration->tree) {
        wlr_scene_node_set_enabled(
            &toplevel->decoration->tree->node, false);
    }

    /* Play minimize animation */
    wjz_animation_start_window_minimize(toplevel);

    /* Focus next window */
    struct wjz_server *server = toplevel->server;
    struct wjz_workspace *ws = server->workspaces[server->current_workspace];
    if (ws) {
        struct wjz_toplevel *wt;
        wl_list_for_each(wt, &ws->toplevels, ws_link) {
            if (wt != toplevel && wt->mapped && !wt->minimized) {
                wjz_toplevel_focus(wt);
                break;
            }
        }
    }
}

static void handle_set_title(struct wl_listener *listener, void *data)
{
    struct wjz_toplevel *toplevel =
        wl_container_of(listener, toplevel, set_title);

    if (toplevel->decoration) {
        wjz_decoration_update(toplevel->decoration);
    }
}

static void handle_ack_configure(struct wl_listener *listener, void *data)
{
    struct wjz_toplevel *toplevel =
        wl_container_of(listener, toplevel, ack_configure);
    struct wlr_xdg_surface_configure *configure = data;
    (void)configure;
}

/*  New toplevel handler  */

static void server_handle_new_toplevel(struct wl_listener *listener, void *data)
{
    struct wjz_server *server =
        wl_container_of(listener, server, new_xdg_toplevel);
    struct wlr_xdg_toplevel *xdg_toplevel = data;

    struct wjz_toplevel *toplevel = calloc(1, sizeof(*toplevel));
    if (!toplevel) return;

    toplevel->xdg_toplevel = xdg_toplevel;
    toplevel->server = server;
    xdg_toplevel->base->data = toplevel;

    /* Create scene tree for this toplevel */
    toplevel->scene_tree =
        wlr_scene_xdg_surface_create(server->scene_ws, xdg_toplevel->base);
    toplevel->width = 800;
    toplevel->height = 600;

    wl_list_insert(&server->toplevels, &toplevel->link);
    wl_list_init(&toplevel->ws_link);

    /* Wire up listeners */
    toplevel->map.notify = handle_toplevel_map;
    wl_signal_add(&xdg_toplevel->base->surface->events.map, &toplevel->map);

    toplevel->unmap.notify = handle_toplevel_unmap;
    wl_signal_add(&xdg_toplevel->base->surface->events.unmap, &toplevel->unmap);

    toplevel->destroy.notify = handle_toplevel_destroy;
    wl_signal_add(&xdg_toplevel->base->events.destroy, &toplevel->destroy);

    toplevel->request_move.notify = handle_request_move;
    wl_signal_add(&xdg_toplevel->events.request_move, &toplevel->request_move);

    toplevel->request_resize.notify = handle_request_resize;
    wl_signal_add(&xdg_toplevel->events.request_resize, &toplevel->request_resize);

    toplevel->request_maximize.notify = handle_request_maximize;
    wl_signal_add(&xdg_toplevel->events.request_maximize,
                  &toplevel->request_maximize);

    toplevel->request_fullscreen.notify = handle_request_fullscreen;
    wl_signal_add(&xdg_toplevel->events.request_fullscreen,
                  &toplevel->request_fullscreen);

    toplevel->request_minimize.notify = handle_request_minimize;
    wl_signal_add(&xdg_toplevel->events.request_minimize,
                  &toplevel->request_minimize);

    toplevel->set_title.notify = handle_set_title;
    wl_signal_add(&xdg_toplevel->events.set_title, &toplevel->set_title);

    toplevel->ack_configure.notify = handle_ack_configure;
    wl_signal_add(&xdg_toplevel->base->events.ack_configure,
                  &toplevel->ack_configure);

    wlr_log(WLR_INFO, "New XDG toplevel created");
}

/*  Public API  */

void wjz_xdg_shell_init(struct wjz_server *server)
{
    server->xdg_shell = wlr_xdg_shell_create(server->wl_display, 3);
    if (!server->xdg_shell) {
        wlr_log(WLR_ERROR, "Failed to create XDG shell");
        return;
    }

    server->new_xdg_toplevel.notify = server_handle_new_toplevel;
    wl_signal_add(&server->xdg_shell->events.new_toplevel,
                  &server->new_xdg_toplevel);

    wlr_log(WLR_INFO, "XDG shell initialized (v3)");
}
