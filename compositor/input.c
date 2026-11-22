/*
 * WJZOS Compositor — input.c
 *
 * Input device management: keyboard, touch, pointer.
 * Handles key bindings, focus, and input routing.
 */

#include "server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon.h>
#include <linux/input-event-codes.h>

/* ── Keyboard ── */

static bool handle_keybinding(struct wjz_server *server, xkb_keysym_t sym, uint32_t modifiers) {
    /* Ctrl+Alt+Backspace = quit (emergency) */
    if (sym == XKB_KEY_BackSpace &&
        (modifiers & (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT))) {
        fprintf(stderr, "[input] Ctrl+Alt+Backspace — 退出\n");
        wl_display_terminate(server->wl_display);
        return true;
    }

    /* Ctrl+Alt+Delete = quit */
    if (sym == XKB_KEY_Delete &&
        (modifiers & (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT))) {
        fprintf(stderr, "[input] Ctrl+Alt+Delete — 退出\n");
        wl_display_terminate(server->wl_display);
        return true;
    }

    return false;
}

static void keyboard_key(struct wl_listener *listener, void *data) {
    struct wjz_keyboard *keyboard = wl_container_of(listener, keyboard, key);
    struct wlr_keyboard_key_event *event = data;
    struct wjz_server *server = keyboard->server;

    /* Translate to xkb */
    uint32_t keycode = event->keycode + 8;
    xkb_keysym_t sym = xkb_state_key_get_one_sym(keyboard->wlr_keyboard->xkb_state, keycode);

    bool handled = false;
    if (event->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
        uint32_t modifiers = wlr_keyboard_get_modifiers(keyboard->wlr_keyboard);
        handled = handle_keybinding(server, sym, modifiers);
    }

    if (!handled) {
        wlr_seat_set_keyboard(server->seat, keyboard->wlr_keyboard);
        wlr_seat_keyboard_notify_key(server->seat, event->time_msec,
                                      event->keycode, event->state);
    }
}

static void keyboard_modifiers(struct wl_listener *listener, void *data) {
    struct wjz_keyboard *keyboard = wl_container_of(listener, keyboard, modifiers);
    wlr_seat_set_keyboard(keyboard->server->seat, keyboard->wlr_keyboard);
    wlr_seat_keyboard_notify_modifiers(keyboard->server->seat,
        &keyboard->wlr_keyboard->modifiers);
}

static void keyboard_destroy(struct wl_listener *listener, void *data) {
    struct wjz_keyboard *keyboard = wl_container_of(listener, keyboard, destroy);
    wl_list_remove(&keyboard->link);
    wl_list_remove(&keyboard->key.link);
    wl_list_remove(&keyboard->modifiers.link);
    wl_list_remove(&keyboard->destroy.link);
    /* Note: wlroots owns the keymap and xkb_state, do not free them here */
    free(keyboard);
}

/* ── Create keyboard ── */

void wjz_keyboard_create(struct wjz_server *server, struct wlr_input_device *device) {
    struct wlr_keyboard *kb = wlr_keyboard_from_input_device(device);

    /* Set keymap */
    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_keymap *keymap = xkb_keymap_new_from_names(ctx, NULL,
        XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (keymap) {
        wlr_keyboard_set_keymap(kb, keymap);
        xkb_keymap_unref(keymap);
    }
    xkb_context_unref(ctx);

    /* Set repeat info */
    wlr_keyboard_set_repeat_info(kb, 25, 600);

    struct wjz_keyboard *keyboard = calloc(1, sizeof(*keyboard));
    keyboard->server = server;
    keyboard->wlr_keyboard = kb;

    wl_signal_add(&kb->events.key, &keyboard->key);
    keyboard->key.notify = keyboard_key;

    wl_signal_add(&kb->events.modifiers, &keyboard->modifiers);
    keyboard->modifiers.notify = keyboard_modifiers;

    wl_signal_add(&device->events.destroy, &keyboard->destroy);
    keyboard->destroy.notify = keyboard_destroy;

    wlr_seat_set_keyboard(server->seat, kb);
    wl_list_insert(&server->keyboards, &keyboard->link);

    fprintf(stderr, "[input] 键盘已添加: %s\n", device->name);
}

/* ── Cursor / Pointer ── */

static void cursor_motion(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, cursor_motion);
    struct wlr_pointer_motion_event *event = data;
    wlr_cursor_move(server->cursor, &event->pointer->base,
                    event->delta_x, event->delta_y);
    wlr_seat_pointer_notify_motion(server->seat, event->time_msec,
                                    server->cursor->x, server->cursor->y);
    wlr_seat_pointer_notify_frame(server->seat);
}

static void cursor_motion_absolute(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, cursor_motion_absolute);
    struct wlr_pointer_motion_absolute_event *event = data;
    wlr_cursor_warp_absolute(server->cursor, &event->pointer->base,
                              event->x, event->y);
    wlr_seat_pointer_notify_motion(server->seat, event->time_msec,
                                    server->cursor->x, server->cursor->y);
    wlr_seat_pointer_notify_frame(server->seat);
}

static void cursor_button(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, cursor_button);
    struct wlr_pointer_button_event *event = data;

    wlr_seat_pointer_notify_button(server->seat, event->time_msec,
                                    event->button, event->state);

    /* Focus the toplevel under cursor on click */
    if (event->state == WL_POINTER_BUTTON_STATE_PRESSED) {
        struct wjz_toplevel *toplevel = wjz_toplevel_at(server,
            server->cursor->x, server->cursor->y);
        if (toplevel)
            wjz_toplevel_focus(toplevel);
    }
}

static void cursor_axis(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, cursor_axis);
    struct wlr_pointer_axis_event *event = data;
    wlr_seat_pointer_notify_axis(server->seat, event->time_msec,
                                  event->orientation, event->delta,
                                  event->delta_discrete, event->source,
                                  event->relative_direction);
    wlr_seat_pointer_notify_frame(server->seat);
}

static void cursor_frame(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, cursor_frame);
    wlr_seat_pointer_notify_frame(server->seat);
}

/* ── Touch ── */

static void cursor_touch_down(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, cursor_touch_down);
    struct wlr_touch_down_event *event = data;

    double lx, ly;
    wlr_cursor_absolute_to_layout_coords(server->cursor, &event->touch->base,
                                          event->x, event->y, &lx, &ly);

    /* Gesture engine */
    wjz_gesture_touch_down(server, event->touch_id, lx, ly);

    /* Focus & send to client */
    struct wjz_toplevel *toplevel = wjz_toplevel_at(server, lx, ly);
    if (toplevel)
        wjz_toplevel_focus(toplevel);

    wlr_seat_touch_notify_down(server->seat, event->touch, event->time_msec,
                                lx, ly);
}

static void cursor_touch_up(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, cursor_touch_up);
    struct wlr_touch_up_event *event = data;

    wjz_gesture_touch_up(server, event->touch_id);
    wlr_seat_touch_notify_up(server->seat, event->touch, event->time_msec,
                              event->touch_id);
}

static void cursor_touch_motion(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, cursor_touch_motion);
    struct wlr_touch_motion_event *event = data;

    double lx, ly;
    wlr_cursor_absolute_to_layout_coords(server->cursor, &event->touch->base,
                                          event->x, event->y, &lx, &ly);

    wjz_gesture_touch_motion(server, event->touch_id, lx, ly);
    wlr_seat_touch_notify_motion(server->seat, event->touch, event->time_msec,
                                  lx, ly);
}

static void cursor_touch_cancel(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, cursor_touch_cancel);
    struct wlr_touch_cancel_event *event = data;
    wlr_seat_touch_notify_cancel(server->seat, event->touch);
}

/* ── Set cursor shape ── */

static void request_set_cursor(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, request_set_cursor);
    struct wlr_seat_pointer_request_set_cursor_event *event = data;

    if (event->seat_client == server->seat->pointer_state.focused_client)
        wlr_cursor_set_surface(server->cursor, event->surface,
                                event->hotspot_x, event->hotspot_y);
}

/* ── Clipboard ── */

static void request_set_selection(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, request_set_selection);
    struct wlr_seat_request_set_selection_event *event = data;
    wlr_seat_set_selection(server->seat, event->source, event->serial);
}

static void request_set_primary_selection(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, request_set_primary_selection);
    struct wlr_seat_request_set_primary_selection_event *event = data;
    wlr_seat_set_primary_selection(server->seat, event->source, event->serial);
}

/* ── New input device dispatch ── */

static void server_new_input(struct wl_listener *listener, void *data) {
    struct wjz_server *server = wl_container_of(listener, server, new_input);
    struct wlr_input_device *device = data;

    switch (device->type) {
    case WLR_INPUT_DEVICE_KEYBOARD:
        wjz_keyboard_create(server, device);
        break;
    case WLR_INPUT_DEVICE_POINTER:
        /* Attach pointer to cursor */
        wlr_cursor_attach_input_device(server->cursor, device);
        break;
    case WLR_INPUT_DEVICE_TOUCH:
        wlr_cursor_attach_input_device(server->cursor, device);
        fprintf(stderr, "[input] 触摸屏已添加: %s\n", device->name);
        break;
    case WLR_INPUT_DEVICE_TABLET:
    case WLR_INPUT_DEVICE_SWITCH:
        break;
    }

    /* Update seat capabilities */
    uint32_t caps = WL_SEAT_CAPABILITY_POINTER;
    if (!wl_list_empty(&server->keyboards))
        caps |= WL_SEAT_CAPABILITY_KEYBOARD;
    /* Touch capability if we have a touch device */
    struct wlr_input_device *d;
    wl_list_for_each(d, &server->backend->devices, link) {
        if (d->type == WLR_INPUT_DEVICE_TOUCH) {
            caps |= WL_SEAT_CAPABILITY_TOUCH;
            break;
        }
    }
    wlr_seat_set_capabilities(server->seat, caps);
}

/* ── Public: init input ── */

void wjz_input_init(struct wjz_server *server) {
    /* Cursor signals */
    wl_signal_add(&server->cursor->events.motion, &server->cursor_motion);
    server->cursor_motion.notify = cursor_motion;

    wl_signal_add(&server->cursor->events.motion_absolute, &server->cursor_motion_absolute);
    server->cursor_motion_absolute.notify = cursor_motion_absolute;

    wl_signal_add(&server->cursor->events.button, &server->cursor_button);
    server->cursor_button.notify = cursor_button;

    wl_signal_add(&server->cursor->events.axis, &server->cursor_axis);
    server->cursor_axis.notify = cursor_axis;

    wl_signal_add(&server->cursor->events.frame, &server->cursor_frame);
    server->cursor_frame.notify = cursor_frame;

    wl_signal_add(&server->cursor->events.touch_down, &server->cursor_touch_down);
    server->cursor_touch_down.notify = cursor_touch_down;

    wl_signal_add(&server->cursor->events.touch_up, &server->cursor_touch_up);
    server->cursor_touch_up.notify = cursor_touch_up;

    wl_signal_add(&server->cursor->events.touch_motion, &server->cursor_touch_motion);
    server->cursor_touch_motion.notify = cursor_touch_motion;

    wl_signal_add(&server->cursor->events.touch_cancel, &server->cursor_touch_cancel);
    server->cursor_touch_cancel.notify = cursor_touch_cancel;

    /* Seat signals */
    wl_signal_add(&server->seat->events.request_set_cursor, &server->request_set_cursor);
    server->request_set_cursor.notify = request_set_cursor;

    wl_signal_add(&server->seat->events.request_set_selection, &server->request_set_selection);
    server->request_set_selection.notify = request_set_selection;

    wl_signal_add(&server->seat->events.request_set_primary_selection,
                  &server->request_set_primary_selection);
    server->request_set_primary_selection.notify = request_set_primary_selection;

    /* Backend input signal */
    wl_signal_add(&server->backend->events.new_input, &server->new_input);
    server->new_input.notify = server_new_input;
}
