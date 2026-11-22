/*
 * animation.c  Compositor animation system
 * Window open/close, minimize/unminimize, workspace switch transitions
 * Uses wl_event_source timer for frame-stepped interpolation
 */

#define _POSIX_C_SOURCE 200809L
#include "server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

/*  Easing functions  */

/* Ease-out cubic: fast start, slow end */
static double ease_out_cubic(double t)
{
    double f = 1.0 - t;
    return 1.0 - f * f * f;
}

/* Ease-in-out cubic */
static double ease_in_out_cubic(double t)
{
    if (t < 0.5) {
        return 4.0 * t * t * t;
    }
    double f = -2.0 * t + 2.0;
    return 1.0 - (f * f * f) / 2.0;
}

/* Ease-out back: slight overshoot then settle */
static double ease_out_back(double t)
{
    double c1 = 1.70158;
    double c3 = c1 + 1.0;
    return 1.0 + c3 * pow(t - 1.0, 3) + c1 * pow(t - 1.0, 2);
}

/*  Helpers  */

static double timespec_diff_ms(const struct timespec *a,
                                const struct timespec *b)
{
    return (a->tv_sec - b->tv_sec) * 1000.0 +
           (a->tv_nsec - b->tv_nsec) / 1000000.0;
}

static double clamp(double v, double lo, double hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static double lerp(double a, double b, double t)
{
    return a + (b - a) * t;
}

/*  Animation application  */

static void apply_animation(struct wjz_animation *anim, double progress)
{
    if (!anim || !anim->toplevel) return;

    struct wjz_toplevel *toplevel = anim->toplevel;
    double t;

    switch (anim->type) {
    case ANIM_WINDOW_OPEN:
        t = ease_out_back(progress);
        {
            double cx = lerp(anim->from_x, anim->to_x, t);
            double cy = lerp(anim->from_y, anim->to_y, t);
            double cw = lerp(anim->from_w, anim->to_w, t);
            double ch = lerp(anim->from_h, anim->to_h, t);

            toplevel->x = (int)cx;
            toplevel->y = (int)cy;
            toplevel->width = (int)cw;
            toplevel->height = (int)ch;

            wlr_scene_node_set_position(&toplevel->scene_tree->node,
                                         toplevel->x, toplevel->y);
        }
        break;

    case ANIM_WINDOW_CLOSE:
        t = ease_in_out_cubic(progress);
        {
            double cx = lerp(anim->from_x, anim->to_x, t);
            double cy = lerp(anim->from_y, anim->to_y, t);
            double cw = lerp(anim->from_w, anim->to_w, t);
            double ch = lerp(anim->from_h, anim->to_h, t);

            toplevel->x = (int)cx;
            toplevel->y = (int)cy;
            toplevel->width = (int)cw;
            toplevel->height = (int)ch;

            wlr_scene_node_set_position(&toplevel->scene_tree->node,
                                         toplevel->x, toplevel->y);

            /* Fade out (via scene node alpha if supported, else just scale) */
            if (progress >= 1.0) {
                wlr_scene_node_set_enabled(&toplevel->scene_tree->node, false);
            }
        }
        break;

    case ANIM_WINDOW_MINIMIZE:
        t = ease_in_out_cubic(progress);
        {
            double cx = lerp(anim->from_x, anim->to_x, t);
            double cy = lerp(anim->from_y, anim->to_y, t);
            double cw = lerp(anim->from_w, anim->to_w, t);
            double ch = lerp(anim->from_h, anim->to_h, t);

            toplevel->x = (int)cx;
            toplevel->y = (int)cy;
            toplevel->width = (int)fmax(cw, 1.0);
            toplevel->height = (int)fmax(ch, 1.0);

            wlr_scene_node_set_position(&toplevel->scene_tree->node,
                                         toplevel->x, toplevel->y);
        }
        break;

    case ANIM_WINDOW_UNMINIMIZE:
        t = ease_out_cubic(progress);
        {
            double cx = lerp(anim->from_x, anim->to_x, t);
            double cy = lerp(anim->from_y, anim->to_y, t);
            double cw = lerp(anim->from_w, anim->to_w, t);
            double ch = lerp(anim->from_h, anim->to_h, t);

            toplevel->x = (int)cx;
            toplevel->y = (int)cy;
            toplevel->width = (int)cw;
            toplevel->height = (int)ch;

            wlr_scene_node_set_position(&toplevel->scene_tree->node,
                                         toplevel->x, toplevel->y);
        }
        break;

    case ANIM_WORKSPACE_SWITCH:
        /* Workspace switch animation is handled by offsetting scene trees */
        t = ease_in_out_cubic(progress);
        {
            struct wjz_server *server = toplevel->server;
            struct wjz_workspace *from_ws = server->workspaces[anim->from_ws];
            struct wjz_workspace *to_ws = server->workspaces[anim->to_ws];

            if (from_ws && from_ws->tree) {
                /* Slide out to the left */
                int offset_x = (int)(-t * 1920);  /* TODO: use actual output width */
                wlr_scene_node_set_position(&from_ws->tree->node, offset_x, 0);
            }
            if (to_ws && to_ws->tree) {
                /* Slide in from the right */
                int offset_x = (int)((1.0 - t) * 1920);
                wlr_scene_node_set_position(&to_ws->tree->node, offset_x, 0);
            }
        }
        break;

    default:
        break;
    }

    /* Update decoration if present */
    if (toplevel->decoration) {
        wjz_decoration_update(toplevel->decoration);
    }
}

/*  Timer callback  */

static int anim_timer_callback(void *data)
{
    struct wjz_server *server = data;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    struct wjz_animation *anim, *tmp;
    bool has_active = false;

    wl_list_for_each_safe(anim, tmp, &server->animations, link) {
        double elapsed = timespec_diff_ms(&now, &anim->start_time);
        double progress = clamp(elapsed / anim->duration_ms, 0.0, 1.0);

        apply_animation(anim, progress);

        if (progress >= 1.0) {
            /* Animation complete */
            struct wjz_toplevel *toplevel = anim->toplevel;

            if (anim->type == ANIM_WINDOW_CLOSE) {
                /* For close animation, the window is already unmapped */
                wlr_scene_node_set_enabled(&toplevel->scene_tree->node, false);
            }

            if (anim->type == ANIM_WORKSPACE_SWITCH) {
                /* Reset workspace tree positions */
                struct wjz_workspace *from_ws =
                    server->workspaces[anim->from_ws];
                struct wjz_workspace *to_ws =
                    server->workspaces[anim->to_ws];
                if (from_ws && from_ws->tree) {
                    wlr_scene_node_set_position(&from_ws->tree->node, 0, 0);
                }
                if (to_ws && to_ws->tree) {
                    wlr_scene_node_set_position(&to_ws->tree->node, 0, 0);
                }
            }

            if (toplevel) {
                toplevel->animation = NULL;
            }

            wl_list_remove(&anim->link);
            free(anim);
        } else {
            has_active = true;
        }
    }

    /* Remove timer if no active animations */
    if (!has_active && server->anim_timer) {
        wl_event_source_remove(server->anim_timer);
        server->anim_timer = NULL;
    }

    return 0;  /* 0 = don't re-arm (we re-arm manually if needed) */
}

static void ensure_anim_timer(struct wjz_server *server)
{
    if (server->anim_timer) return;

    server->anim_timer = wl_event_source_timer(
        server->wl_event_loop, ANIM_FRAME_INTERVAL_MS,
        anim_timer_callback, server);
}

/*  Public API  */

void wjz_animation_init(struct wjz_server *server)
{
    wl_list_init(&server->animations);
    server->anim_timer = NULL;
    wlr_log(WLR_INFO, "Animation system initialized (duration=%dms, %dfps)",
            ANIM_DURATION_MS, 1000 / ANIM_FRAME_INTERVAL_MS);
}

void wjz_animation_start_window_open(struct wjz_toplevel *toplevel)
{
    if (!toplevel) return;

    struct wjz_server *server = toplevel->server;

    struct wjz_animation *anim = calloc(1, sizeof(*anim));
    if (!anim) return;

    anim->type = ANIM_WINDOW_OPEN;
    anim->duration_ms = ANIM_DURATION_MS;
    anim->toplevel = toplevel;
    clock_gettime(CLOCK_MONOTONIC, &anim->start_time);

    /* Start from center, small */
    anim->from_x = toplevel->x + toplevel->width / 2;
    anim->from_y = toplevel->y + toplevel->height / 2;
    anim->from_w = 10;
    anim->from_h = 10;
    anim->to_x = toplevel->x;
    anim->to_y = toplevel->y;
    anim->to_w = toplevel->width;
    anim->to_h = toplevel->height;

    toplevel->animation = anim;
    wl_list_insert(&server->animations, &anim->link);
    ensure_anim_timer(server);
}

void wjz_animation_start_window_close(struct wjz_toplevel *toplevel)
{
    if (!toplevel) return;

    struct wjz_server *server = toplevel->server;

    struct wjz_animation *anim = calloc(1, sizeof(*anim));
    if (!anim) return;

    anim->type = ANIM_WINDOW_CLOSE;
    anim->duration_ms = ANIM_DURATION_MS;
    anim->toplevel = toplevel;
    clock_gettime(CLOCK_MONOTONIC, &anim->start_time);

    anim->from_x = toplevel->x;
    anim->from_y = toplevel->y;
    anim->from_w = toplevel->width;
    anim->from_h = toplevel->height;

    /* Shrink to center */
    anim->to_x = toplevel->x + toplevel->width / 2;
    anim->to_y = toplevel->y + toplevel->height / 2;
    anim->to_w = 10;
    anim->to_h = 10;

    toplevel->animation = anim;
    wl_list_insert(&server->animations, &anim->link);
    ensure_anim_timer(server);
}

void wjz_animation_start_window_minimize(struct wjz_toplevel *toplevel)
{
    if (!toplevel) return;

    struct wjz_server *server = toplevel->server;

    struct wjz_animation *anim = calloc(1, sizeof(*anim));
    if (!anim) return;

    anim->type = ANIM_WINDOW_MINIMIZE;
    anim->duration_ms = ANIM_DURATION_MS;
    anim->toplevel = toplevel;
    clock_gettime(CLOCK_MONOTONIC, &anim->start_time);

    anim->from_x = toplevel->x;
    anim->from_y = toplevel->y;
    anim->from_w = toplevel->width;
    anim->from_h = toplevel->height;

    /* Shrink to bottom-left corner */
    anim->to_x = 0;
    anim->to_y = 1080 - 10;  /* TODO: use actual output height */
    anim->to_w = 10;
    anim->to_h = 10;

    toplevel->animation = anim;
    wl_list_insert(&server->animations, &anim->link);
    ensure_anim_timer(server);
}

void wjz_animation_start_window_unminimize(struct wjz_toplevel *toplevel,
                                            int target_x, int target_y,
                                            int target_w, int target_h)
{
    if (!toplevel) return;

    struct wjz_server *server = toplevel->server;

    struct wjz_animation *anim = calloc(1, sizeof(*anim));
    if (!anim) return;

    anim->type = ANIM_WINDOW_UNMINIMIZE;
    anim->duration_ms = ANIM_DURATION_MS;
    anim->toplevel = toplevel;
    clock_gettime(CLOCK_MONOTONIC, &anim->start_time);

    anim->from_x = 0;
    anim->from_y = 1080 - 10;
    anim->from_w = 10;
    anim->from_h = 10;

    anim->to_x = target_x;
    anim->to_y = target_y;
    anim->to_w = target_w;
    anim->to_h = target_h;

    toplevel->animation = anim;
    wl_list_insert(&server->animations, &anim->link);
    ensure_anim_timer(server);
}

void wjz_animation_start_workspace_switch(struct wjz_server *server,
                                           int from, int to)
{
    struct wjz_animation *anim = calloc(1, sizeof(*anim));
    if (!anim) return;

    anim->type = ANIM_WORKSPACE_SWITCH;
    anim->duration_ms = ANIM_DURATION_MS;
    anim->from_ws = from;
    anim->to_ws = to;
    anim->toplevel = NULL;
    clock_gettime(CLOCK_MONOTONIC, &anim->start_time);

    /* We need a dummy toplevel pointer for the animation loop.
     * Use the first toplevel of the new workspace if available. */
    if (server->workspaces[to]) {
        struct wjz_toplevel *wt;
        wl_list_for_each(wt, &server->workspaces[to]->toplevels, ws_link) {
            anim->toplevel = wt;
            break;
        }
    }
    if (!anim->toplevel && server->workspaces[from]) {
        struct wjz_toplevel *wt;
        wl_list_for_each(wt, &server->workspaces[from]->toplevels, ws_link) {
            anim->toplevel = wt;
            break;
        }
    }

    wl_list_insert(&server->animations, &anim->link);
    ensure_anim_timer(server);
}

void wjz_animation_cancel(struct wjz_animation *anim)
{
    if (!anim) return;

    wl_list_remove(&anim->link);

    if (anim->toplevel) {
        anim->toplevel->animation = NULL;
    }

    free(anim);
}
