/*
 * WJZOS Compositor — output.c
 *
 * Display output management: creation, frame rendering, power control.
 * Handles DRM/KMS output lifecycle and per-frame scene rendering.
 */

#include "server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ── Frame callback ── */

static void output_frame(struct wl_listener *listener, void *data) {
    struct wjz_output *output = wl_container_of(listener, output, frame);
    struct wlr_scene_output *scene_output = output->scene_output;

    /* Render the scene graph for this output */
    wlr_scene_output_commit(scene_output, NULL);

    /* Send frame timing to clients */
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_scene_output_send_frame_done(scene_output, &now);
}

/* ── Output destroy ── */

static void output_destroy(struct wl_listener *listener, void *data) {
    struct wjz_output *output = wl_container_of(listener, output, destroy);

    wl_list_remove(&output->link);
    wl_list_remove(&output->frame.link);
    wl_list_remove(&output->destroy.link);
    wl_list_remove(&output->request_state.link);

    free(output);
    fprintf(stderr, "[output] 已移除\n");
}

/* ── Output request_state (DPMS, mode, etc.) ── */

static void output_request_state(struct wl_listener *listener, void *data) {
    struct wjz_output *output = wl_container_of(listener, output, request_state);
    const struct wlr_output_event_request_state *event = data;
    wlr_output_commit_state(output->wlr_output, event->state);
}

/* ── Auto-configure output mode ── */

static void output_configure(struct wjz_output *output) {
    struct wlr_output *wlr = output->wlr_output;

    /* Prefer the preferred mode */
    struct wlr_output_mode *mode = wlr_output_preferred_mode(wlr);
    if (mode) {
        struct wlr_output_state state;
        wlr_output_state_init(&state);
        wlr_output_state_set_mode(&state, mode);
        wlr_output_commit_state(wlr, &state);
        wlr_output_state_finish(&state);
    }

    /* Enable the output */
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_enabled(&state, true);
    wlr_output_commit_state(wlr, &state);
    wlr_output_state_finish(&state);

    fprintf(stderr, "[output] %s: %dx%d@%.1fHz\n",
            wlr->name, wlr->width, wlr->height,
            mode ? (double)mode->refresh / 1000.0 : 0.0);
}

/* ── Public: new output ── */

void wjz_output_create(struct wjz_server *server, struct wlr_output *wlr_output) {
    struct wjz_output *output = calloc(1, sizeof(*output));
    output->server = server;
    output->wlr_output = wlr_output;

    /* Add to output layout */
    wlr_output_layout_add_auto(server->output_layout, wlr_output);

    /* Create scene output */
    output->scene_output = wlr_scene_output_create(server->scene, wlr_output);

    /* Signals */
    wl_signal_add(&wlr_output->events.frame, &output->frame);
    output->frame.notify = output_frame;

    wl_signal_add(&wlr_output->events.destroy, &output->destroy);
    output->destroy.notify = output_destroy;

    wl_signal_add(&wlr_output->events.request_state, &output->request_state);
    output->request_state.notify = output_request_state;

    wl_list_insert(&server->outputs, &output->link);

    /* Configure mode */
    output_configure(output);

    fprintf(stderr, "[output] 已添加: %s\n", wlr_output->name);
}

/* ── Power control (DPMS) ── */

void wjz_output_set_power(struct wjz_output *output, bool on) {
    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_enabled(&state, on);
    wlr_output_commit_state(output->wlr_output, &state);
    wlr_output_state_finish(&state);
    fprintf(stderr, "[output] %s: %s\n",
            output->wlr_output->name, on ? "开" : "关");
}
