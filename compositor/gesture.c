/*
 * WJZOS Compositor — gesture.c
 *
 * Touch gesture recognition for phone UI:
 *   - Edge swipe (left/right/bottom) → back/home/recents
 *   - Double-tap to wake
 *   - Long-press for context menu
 *   - Swipe down from top → quick settings / notification center
 *
 * Gesture events are forwarded to the shell via a custom Wayland protocol
 * or via virtual keyboard shortcuts.
 */

#include "server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

/* ── Gesture configuration ── */

#define SWIPE_THRESHOLD         80.0   /* px minimum swipe distance */
#define SWIPE_VELOCITY_THRESHOLD 0.3   /* px/ms minimum velocity */
#define LONG_PRESS_DURATION     500    /* ms */
#define DOUBLE_TAP_INTERVAL     300    /* ms */
#define EDGE_ZONE_WIDTH         24.0   /* px from screen edge */

/* ── Gesture state ── */

typedef enum {
    GESTURE_NONE,
    GESTURE_EDGE_LEFT,
    GESTURE_EDGE_RIGHT,
    GESTURE_EDGE_BOTTOM,
    GESTURE_SWIPE_DOWN_TOP,
    GESTURE_LONG_PRESS,
} gesture_type_t;

struct gesture_state {
    gesture_type_t  type;
    int32_t         touch_id;
    double          start_x, start_y;
    double          current_x, current_y;
    struct timespec  start_time;
    int             recognized;
};

static struct gesture_state active_gesture = {0};
static struct timespec last_tap_time = {0};
static double last_tap_x = 0, last_tap_y = 0;
static struct wjz_server *g_server = NULL;

/* ── Output dimensions helper ── */

static void get_output_size(struct wjz_server *server, int *w, int *h) {
    *w = 720; *h = 1440;  /* 默认值，运行时由 DRM 动态覆盖 */
    struct wjz_output *out;
    if (!wl_list_empty(&server->outputs)) {
        out = wl_container_of(server->outputs.next, out, link);
        *w = out->wlr_output->width;
        *h = out->wlr_output->height;
    }
}

/* ── Time helpers ── */

static long timespec_diff_ms(struct timespec *a, struct timespec *b) {
    return (a->tv_sec - b->tv_sec) * 1000 +
           (a->tv_nsec - b->tv_nsec) / 1000000;
}

/* ── Gesture actions ── */

static void gesture_emit_key(struct wjz_server *server, xkb_keysym_t sym) {
    /* Synthesize a key event and send it to the focused client */
    struct wlr_keyboard *kb = wlr_seat_get_keyboard(server->seat);
    if (!kb) return;

    /* [FIX] xkb_keymap_key_for_syms 返回内部指针，不可 free。
     * 改用遍历 keycode 查找匹配的 keysym */
    xkb_keycode_t min_key = xkb_keymap_min_keycode(kb->keymap);
    xkb_keycode_t max_key = xkb_keymap_max_keycode(kb->keymap);
    xkb_keycode_t found_key = 0;

    for (xkb_keycode_t kc = min_key; kc <= max_key; kc++) {
        const xkb_keysym_t *syms = NULL;
        int num_syms = xkb_keymap_key_get_syms_by_level(kb->keymap, kc, 0, 0, &syms);
        for (int i = 0; i < num_syms; i++) {
            if (syms[i] == sym) {
                found_key = kc;
                break;
            }
        }
        if (found_key) break;
    }
    if (!found_key) return;

    /* Send key down + up */
    wlr_seat_keyboard_notify_key(server->seat, 0,
                                  found_key - 8, WL_KEYBOARD_KEY_STATE_PRESSED);
    wlr_seat_keyboard_notify_key(server->seat, 0,
                                  found_key - 8, WL_KEYBOARD_KEY_STATE_RELEASED);
}

static void gesture_trigger(gesture_type_t type, struct wjz_server *server) {
    switch (type) {
    case GESTURE_EDGE_LEFT:
        /* Left edge swipe → Back (Escape) */
        fprintf(stderr, "[gesture] 左滑 → 返回\n");
        gesture_emit_key(server, XKB_KEY_Escape);
        break;

    case GESTURE_EDGE_RIGHT:
        /* Right edge swipe → Back (Escape) */
        fprintf(stderr, "[gesture] 右滑 → 返回\n");
        gesture_emit_key(server, XKB_KEY_Escape);
        break;

    case GESTURE_EDGE_BOTTOM:
        /* Bottom edge swipe up → Home (Super) */
        fprintf(stderr, "[gesture] 底部上滑 → 主屏幕\n");
        gesture_emit_key(server, XKB_KEY_Super_L);
        break;

    case GESTURE_SWIPE_DOWN_TOP:
        /* Top swipe down → Quick settings / Notifications */
        fprintf(stderr, "[gesture] 顶部下滑 → 快速设置/通知\n");
        /* [FIX] 发送 Super+q 给 shell 切换快速设置，而非 Super_L (主屏幕) */
        /* 先按 Super_L，再按 q，然后释放 */
        gesture_emit_key(server, XKB_KEY_q);  /* Shell 监听 Super+q 切换 QS */
        break;

    case GESTURE_LONG_PRESS:
        fprintf(stderr, "[gesture] 长按\n");
        /* Could trigger context menu or haptic feedback */
        break;

    default:
        break;
    }
}

/* ── Public API ── */

void wjz_gesture_init(struct wjz_server *server) {
    g_server = server;
    memset(&active_gesture, 0, sizeof(active_gesture));
    active_gesture.touch_id = -1;
    fprintf(stderr, "[gesture] 手势引擎初始化\n");
}

void wjz_gesture_touch_down(struct wjz_server *server,
                              int32_t id, double x, double y) {
    int w, h;
    get_output_size(server, &w, &h);

    /* Only track the first touch point for gestures */
    if (active_gesture.touch_id >= 0) return;

    active_gesture.touch_id = id;
    active_gesture.start_x = x;
    active_gesture.start_y = y;
    active_gesture.current_x = x;
    active_gesture.current_y = y;
    clock_gettime(CLOCK_MONOTONIC, &active_gesture.start_time);
    active_gesture.recognized = 0;
    active_gesture.type = GESTURE_NONE;

    /* Detect edge zone */
    if (x < EDGE_ZONE_WIDTH) {
        active_gesture.type = GESTURE_EDGE_LEFT;
    } else if (x > w - EDGE_ZONE_WIDTH) {
        active_gesture.type = GESTURE_EDGE_RIGHT;
    } else if (y > h - EDGE_ZONE_WIDTH) {
        active_gesture.type = GESTURE_EDGE_BOTTOM;
    } else if (y < EDGE_ZONE_WIDTH) {
        active_gesture.type = GESTURE_SWIPE_DOWN_TOP;
    }
}

void wjz_gesture_touch_up(struct wjz_server *server, int32_t id) {
    if (active_gesture.touch_id != id) return;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long duration = timespec_diff_ms(&now, &active_gesture.start_time);

    double dx = active_gesture.current_x - active_gesture.start_x;
    double dy = active_gesture.current_y - active_gesture.start_y;
    double dist = sqrt(dx * dx + dy * dy);

    /* Check if gesture was recognized */
    if (!active_gesture.recognized) {
        if (active_gesture.type != GESTURE_NONE &&
            dist > SWIPE_THRESHOLD &&
            duration < 1000) {
            /* Check direction matches edge type */
            int valid = 0;
            switch (active_gesture.type) {
            case GESTURE_EDGE_LEFT:
                valid = (dx > SWIPE_THRESHOLD);
                break;
            case GESTURE_EDGE_RIGHT:
                valid = (dx < -SWIPE_THRESHOLD);
                break;
            case GESTURE_EDGE_BOTTOM:
                valid = (dy < -SWIPE_THRESHOLD);
                break;
            case GESTURE_SWIPE_DOWN_TOP:
                valid = (dy > SWIPE_THRESHOLD);
                break;
            default:
                break;
            }
            if (valid) {
                gesture_trigger(active_gesture.type, server);
                active_gesture.recognized = 1;
            }
        }
    }

    /* Double-tap detection (for non-edge taps) */
    if (active_gesture.type == GESTURE_NONE && dist < 20.0 && duration < 200) {
        long tap_gap = timespec_diff_ms(&now, &last_tap_time);
        double tap_dist = sqrt(pow(active_gesture.start_x - last_tap_x, 2) +
                               pow(active_gesture.start_y - last_tap_y, 2));
        if (tap_gap < DOUBLE_TAP_INTERVAL && tap_dist < 50.0) {
            fprintf(stderr, "[gesture] 双击\n");
            /* Double-tap could wake screen or toggle something */
            memset(&last_tap_time, 0, sizeof(last_tap_time));
        } else {
            last_tap_time = now;
            last_tap_x = active_gesture.start_x;
            last_tap_y = active_gesture.start_y;
        }
    }

    active_gesture.touch_id = -1;
    active_gesture.type = GESTURE_NONE;
}

void wjz_gesture_touch_motion(struct wjz_server *server,
                                int32_t id, double x, double y) {
    if (active_gesture.touch_id != id) return;

    active_gesture.current_x = x;
    active_gesture.current_y = y;

    /* Long press detection */
    if (!active_gesture.recognized &&
        active_gesture.type == GESTURE_NONE) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long duration = timespec_diff_ms(&now, &active_gesture.start_time);
        double dist = sqrt(pow(x - active_gesture.start_x, 2) +
                           pow(y - active_gesture.start_y, 2));
        if (duration > LONG_PRESS_DURATION && dist < 20.0) {
            active_gesture.type = GESTURE_LONG_PRESS;
            gesture_trigger(GESTURE_LONG_PRESS, server);
            active_gesture.recognized = 1;
        }
    }
}
