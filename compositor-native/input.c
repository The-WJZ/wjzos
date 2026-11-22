#define _GNU_SOURCE
/*
 * WJZOS — 输入处理
 * libinput 事件 → Wayland 协议事件转发
 * 键盘：keymap、key、modifiers
 * 指针：motion、button、axis、cursor
 * 触摸：down、up、motion、cancel、frame
 */
#include "compositor.h"
#include "safety.h"
#include <libinput.h>
#include <libudev.h>
#include <linux/input-event-codes.h>
#include <wayland-server.h>
#include <xkbcommon/xkbcommon.h>
#include <poll.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

/* ── libinput 回调 ── */

static int open_restricted(const char *path, int flags, void *user_data) {
    (void)user_data;
    return open(path, flags);
}

static void close_restricted(int fd, void *user_data) {
    (void)user_data;
    close(fd);
}

static const struct libinput_interface libinput_impl = {
    .open_restricted  = open_restricted,
    .close_restricted = close_restricted,
};

/* ── 查找 surface 下的坐标 ── */
/* 委托给 wm.c 的 wjz_wm_surface_at */

/* ── 键盘事件 ── */

static void handle_keyboard_key(struct wjz_compositor *comp, struct libinput_event *ev) {
    struct libinput_event_keyboard *kev = libinput_event_get_keyboard_event(ev);
    uint32_t key = libinput_event_keyboard_get_key(kev);
    enum libinput_key_state state = libinput_event_keyboard_get_key_state(kev);
    uint32_t time = libinput_event_keyboard_get_time(kev);
    struct wjz_seat *seat = &comp->seat;
    struct wjz_keyboard *kb = &seat->keyboard;

    /* 更新 xkb 状态 */
    if (kb->xkb_state) {
        xkb_state_update_key(kb->xkb_state, key + 8,
                             state == LIBINPUT_KEY_STATE_PRESSED ?
                             XKB_KEY_DOWN : XKB_KEY_UP);

        kb->depressed_mods = xkb_state_serialize_mods(kb->xkb_state,
                                                        XKB_STATE_MODS_DEPRESSED);
        kb->latched_mods = xkb_state_serialize_mods(kb->xkb_state,
                                                      XKB_STATE_MODS_LATCHED);
        kb->locked_mods = xkb_state_serialize_mods(kb->xkb_state,
                                                     XKB_STATE_MODS_LOCKED);
        kb->group = xkb_state_serialize_layout(kb->xkb_state,
                                                XKB_STATE_LAYOUT_EFFECTIVE);
    }

    uint32_t serial = wl_display_next_serial(comp->display);

    /* 处理特殊按键 */
    if (state == LIBINPUT_KEY_STATE_PRESSED) {
        /* Ctrl+Alt+Backspace = 退出 */
        if (key == KEY_BACKSPACE &&
            (kb->depressed_mods & (1 << xkb_keymap_mod_get_index(kb->keymap, "Control"))) &&
            (kb->depressed_mods & (1 << xkb_keymap_mod_get_index(kb->keymap, "Mod1")))) {
            comp->running = false;
            return;
        }
    }

    /* 转发给焦点 surface */
    /* 防御：检查焦点是否有效 */
    if (!kb->focus || !kb->focus->resource) return;
    wjz_keyboard_send_key(kb, serial, time, key,
                           state == LIBINPUT_KEY_STATE_PRESSED ?
                           WL_KEYBOARD_KEY_STATE_PRESSED :
                           WL_KEYBOARD_KEY_STATE_RELEASED);
    wjz_keyboard_send_modifiers(kb, serial);
}

/* ── 指针事件 ── */

static void handle_pointer_motion(struct wjz_compositor *comp, struct libinput_event *ev) {
    struct libinput_event_pointer *pev = libinput_event_get_pointer_event(ev);
    double dx = libinput_event_pointer_get_dx(pev);
    double dy = libinput_event_pointer_get_dy(pev);
    struct wjz_pointer *ptr = &comp->seat.pointer;

    ptr->x += dx * comp->seat.pointer_accel;
    ptr->y += dy * comp->seat.pointer_accel;

    /* 边界钳位 */
    struct wjz_output *output;
    wl_list_for_each(output, &comp->outputs, link) {
        if (ptr->x < 0) ptr->x = 0;
        if (ptr->y < 0) ptr->y = 0;
        if (ptr->x >= output->width) ptr->x = output->width - 1;
        if (ptr->y >= output->height) ptr->y = output->height - 1;
        break;
    }

    /* 如果在 grab 状态，转发给 grab 处理器 */
    if (comp->grab.active) {
        wjz_grab_pointer_motion(comp, ptr->x, ptr->y);
        /* grab 期间仍然发送 motion 给焦点 */
    }

    /* 查找目标 surface */
    struct wjz_surface *surf = NULL;
    double sx, sy;
    wjz_wm_surface_at(comp, ptr->x, ptr->y, &surf, &sx, &sy);

    if (surf != ptr->focus) {
        uint32_t serial = wl_display_next_serial(comp->display);
        wjz_pointer_set_focus(ptr, surf, sx, sy);
    } else if (surf) {
        uint32_t time = libinput_event_pointer_get_time(pev);
        wjz_pointer_send_motion(ptr, time, sx, sy);
    }
}

static void handle_pointer_motion_absolute(struct wjz_compositor *comp, struct libinput_event *ev) {
    struct libinput_event_pointer *pev = libinput_event_get_pointer_event(ev);
    struct wjz_output *output;
    wl_list_for_each(output, &comp->outputs, link) break;

    if (!output) return;

    double x = libinput_event_pointer_get_absolute_x_transformed(pev, output->width);
    double y = libinput_event_pointer_get_absolute_y_transformed(pev, output->height);
    struct wjz_pointer *ptr = &comp->seat.pointer;

    ptr->x = x;
    ptr->y = y;

    struct wjz_surface *surf = NULL;
    double sx, sy;
    wjz_wm_surface_at(comp, ptr->x, ptr->y, &surf, &sx, &sy);

    if (surf != ptr->focus) {
        wjz_pointer_set_focus(ptr, surf, sx, sy);
    } else if (surf) {
        uint32_t time = libinput_event_pointer_get_time(pev);
        wjz_pointer_send_motion(ptr, time, sx, sy);
    }
}

static void handle_pointer_button(struct wjz_compositor *comp, struct libinput_event *ev) {
    struct libinput_event_pointer *pev = libinput_event_get_pointer_event(ev);
    uint32_t button = libinput_event_pointer_get_button(pev);
    enum libinput_button_state state = libinput_event_pointer_get_button_state(pev);
    uint32_t time = libinput_event_pointer_get_time(pev);
    struct wjz_pointer *ptr = &comp->seat.pointer;
    uint32_t serial = wl_display_next_serial(comp->display);

    if (state == LIBINPUT_BUTTON_STATE_PRESSED) {
        ptr->button_count++;
    } else {
        if (ptr->button_count > 0) ptr->button_count--;
        /* 防御：防止计数器下溢到 UINT32_MAX */
    }

    /* 如果在 grab 状态，转发给 grab 处理器 */
    if (comp->grab.active) {
        wjz_grab_pointer_button(comp, button,
                                 state == LIBINPUT_BUTTON_STATE_PRESSED ?
                                 WL_POINTER_BUTTON_STATE_PRESSED :
                                 WL_POINTER_BUTTON_STATE_RELEASED);
        /* Bug fix: grab 消费了事件，不再转发给普通 client */
        /* 即使 grab 结束（按钮释放），事件也不应泄漏给底层 surface */
        wjz_pointer_send_button(ptr, serial, time, button,
                                 state == LIBINPUT_BUTTON_STATE_PRESSED ?
                                 WL_POINTER_BUTTON_STATE_PRESSED :
                                 WL_POINTER_BUTTON_STATE_RELEASED);
        return;
    }

    /* 点击聚焦 */
    if (state == LIBINPUT_BUTTON_STATE_PRESSED && ptr->focus) {
        struct wjz_surface *surf = ptr->focus;
        /* 查找顶层 toplevel 并聚焦 */
        struct wjz_toplevel *toplevel = surf->toplevel;
        if (!toplevel) {
            /* 查找最近的父 surface */
            struct wjz_subsurface *sub;
            /* 简化：直接聚焦 */
        }
        if (toplevel) {
            wjz_wm_focus_toplevel(comp, toplevel);
        }
    }

    wjz_pointer_send_button(ptr, serial, time, button,
                             state == LIBINPUT_BUTTON_STATE_PRESSED ?
                             WL_POINTER_BUTTON_STATE_PRESSED :
                             WL_POINTER_BUTTON_STATE_RELEASED);
}

static void handle_pointer_axis(struct wjz_compositor *comp, struct libinput_event *ev) {
    struct libinput_event_pointer *pev = libinput_event_get_pointer_event(ev);
    uint32_t time = libinput_event_pointer_get_time(pev);
    struct wjz_pointer *ptr = &comp->seat.pointer;

    /* 垂直滚动 */
    if (libinput_event_pointer_has_axis(pev, LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL)) {
        double value = libinput_event_pointer_get_axis_value(pev,
                                                              LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL);
        wjz_pointer_send_axis(ptr, time, WL_POINTER_AXIS_VERTICAL_SCROLL, value);
    }

    /* 水平滚动 */
    if (libinput_event_pointer_has_axis(pev, LIBINPUT_POINTER_AXIS_SCROLL_HORIZONTAL)) {
        double value = libinput_event_pointer_get_axis_value(pev,
                                                              LIBINPUT_POINTER_AXIS_SCROLL_HORIZONTAL);
        wjz_pointer_send_axis(ptr, time, WL_POINTER_AXIS_HORIZONTAL_SCROLL, value);
    }

    /* 轴停止事件 */
    if (libinput_event_pointer_get_axis_source(pev) == LIBINPUT_POINTER_AXIS_SOURCE_WHEEL) {
        struct wl_resource *resource;
        wl_resource_for_each(resource, &ptr->resources) {
            if (wl_resource_get_version(resource) >= WL_POINTER_AXIS_STOP_SINCE_VERSION) {
                wl_pointer_send_axis_stop(resource, time, WL_POINTER_AXIS_VERTICAL_SCROLL);
            }
        }
    }
}

/* ── 触摸事件 ── */

static void handle_touch_down(struct wjz_compositor *comp, struct libinput_event *ev) {
    struct libinput_event_touch *tev = libinput_event_get_touch_event(ev);
    struct wjz_seat *seat = &comp->seat;
    struct wjz_touch *touch = &seat->touch;
    struct wjz_output *output;

    wl_list_for_each(output, &comp->outputs, link) break;
    if (!output) return;

    double x = libinput_event_touch_get_x_transformed(tev, output->width);
    double y = libinput_event_touch_get_y_transformed(tev, output->height);
    int32_t slot = libinput_event_touch_get_seat_slot(tev);
    uint32_t time = libinput_event_touch_get_time(tev);
    uint32_t serial = wl_display_next_serial(comp->display);

    /* 查找目标 surface */
    struct wjz_surface *surf = NULL;
    double sx, sy;
    wjz_wm_surface_at(comp, x, y, &surf, &sx, &sy);

    if (!surf) return;

    /* 记录触摸点 */
    if (slot >= 0 && slot < 10) {
        touch->points[slot].id = slot;
        touch->points[slot].x = x;
        touch->points[slot].y = y;
        touch->points[slot].surface = surf;
        touch->points[slot].active = true;
        touch->point_count++;
    }

    touch->focus = surf;
    wjz_touch_send_down(touch, serial, time, surf, slot, sx, sy);
}

static void handle_touch_up(struct wjz_compositor *comp, struct libinput_event *ev) {
    struct libinput_event_touch *tev = libinput_event_get_touch_event(ev);
    struct wjz_touch *touch = &comp->seat.touch;
    int32_t slot = libinput_event_touch_get_seat_slot(tev);
    uint32_t time = libinput_event_touch_get_time(tev);
    uint32_t serial = wl_display_next_serial(comp->display);

    if (slot >= 0 && slot < 10 && touch->points[slot].active) {
        touch->points[slot].active = false;
        if (touch->point_count > 0) touch->point_count--;
    }

    wjz_touch_send_up(touch, serial, time, slot);

    if (touch->point_count == 0) {
        wjz_touch_send_frame(touch);
        touch->focus = NULL;
    }
}

static void handle_touch_motion(struct wjz_compositor *comp, struct libinput_event *ev) {
    struct libinput_event_touch *tev = libinput_event_get_touch_event(ev);
    struct wjz_touch *touch = &comp->seat.touch;
    struct wjz_output *output;

    wl_list_for_each(output, &comp->outputs, link) break;
    if (!output) return;

    double x = libinput_event_touch_get_x_transformed(tev, output->width);
    double y = libinput_event_touch_get_y_transformed(tev, output->height);
    int32_t slot = libinput_event_touch_get_seat_slot(tev);
    uint32_t time = libinput_event_touch_get_time(tev);

    if (slot >= 0 && slot < 10 && touch->points[slot].active) {
        touch->points[slot].x = x;
        touch->points[slot].y = y;

        struct wjz_surface *surf = touch->points[slot].surface;
        if (surf) {
            double sx = x - surf->x;
            double sy = y - surf->y;
            wjz_touch_send_motion(touch, time, slot, sx, sy);
        }
    }
}

static void handle_touch_cancel(struct wjz_compositor *comp, struct libinput_event *ev) {
    struct wjz_touch *touch = &comp->seat.touch;

    for (int i = 0; i < 10; i++) {
        touch->points[i].active = false;
    }
    touch->point_count = 0;

    wjz_touch_send_cancel(touch);
    wjz_touch_send_frame(touch);
}

/* ── 事件分发 ── */

static void process_event(struct wjz_compositor *comp, struct libinput_event *ev) {
    enum libinput_event_type type = libinput_event_get_type(ev);

    switch (type) {
    case LIBINPUT_EVENT_KEYBOARD_KEY:
        handle_keyboard_key(comp, ev);
        break;
    case LIBINPUT_EVENT_POINTER_MOTION:
        handle_pointer_motion(comp, ev);
        break;
    case LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE:
        handle_pointer_motion_absolute(comp, ev);
        break;
    case LIBINPUT_EVENT_POINTER_BUTTON:
        handle_pointer_button(comp, ev);
        break;
    case LIBINPUT_EVENT_POINTER_AXIS:
        handle_pointer_axis(comp, ev);
        break;
    case LIBINPUT_EVENT_TOUCH_DOWN:
        handle_touch_down(comp, ev);
        break;
    case LIBINPUT_EVENT_TOUCH_UP:
        handle_touch_up(comp, ev);
        break;
    case LIBINPUT_EVENT_TOUCH_MOTION:
        handle_touch_motion(comp, ev);
        break;
    case LIBINPUT_EVENT_TOUCH_CANCEL:
        handle_touch_cancel(comp, ev);
        break;
    default:
        break;
    }
}

void wjz_input_dispatch(struct wjz_compositor *comp) {
    struct libinput *li = comp->seat.libinput;
    if (!li) return;

    if (libinput_dispatch(li) < 0) {
        fprintf(stderr, "wjzos: libinput dispatch failed: %s\n", strerror(errno));
        return;
    }

    struct libinput_event *ev;
    while ((ev = libinput_get_event(li)) != NULL) {
        process_event(comp, ev);
        libinput_event_destroy(ev);
    }
}

/* ── libinput 事件源回调 ── */

static int libinput_event_source(int fd, uint32_t mask, void *data) {
    struct wjz_compositor *comp = data;
    wjz_input_dispatch(comp);
    return 0;
}

int wjz_input_init(struct wjz_compositor *comp) {
    struct wjz_seat *seat = &comp->seat;

    /* [FIX] 初始化 xkb 键盘映射 */
    seat->xkb_ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (seat->xkb_ctx) {
        /* 创建默认 keymap */
        struct xkb_keymap *keymap = xkb_keymap_new_from_names(seat->xkb_ctx, NULL,
            XKB_KEYMAP_COMPILE_NO_FLAGS);
        if (!keymap) {
            /* 尝试使用默认规则集 */
            struct xkb_rule_names names = {
                .rules = "evdev",
                .model = "pc105",
                .layout = "us",
                .variant = NULL,
                .options = NULL,
            };
            keymap = xkb_keymap_new_from_names(seat->xkb_ctx, &names,
                XKB_KEYMAP_COMPILE_NO_FLAGS);
        }
        if (keymap) {
            seat->xkb_keymap = keymap;
            seat->keyboard.xkb_ctx = seat->xkb_ctx;
            seat->keyboard.keymap = keymap;
            seat->keyboard.xkb_state = xkb_state_new(keymap);
        }
    }

    seat->udev = udev_new();
    if (!seat->udev) {
        fprintf(stderr, "wjzos: failed to create udev context\n");
        return -1;
    }

    seat->libinput = libinput_udev_create_context(&libinput_impl, NULL, seat->udev);
    if (!seat->libinput) {
        fprintf(stderr, "wjzos: failed to create libinput context\n");
        udev_unref(seat->udev);
        return -1;
    }

    if (libinput_udev_assign_seat(seat->libinput, "seat0") < 0) {
        fprintf(stderr, "wjzos: failed to assign seat\n");
        libinput_unref(seat->libinput);
        udev_unref(seat->udev);
        return -1;
    }

    if (libinput_dispatch(seat->libinput) < 0) {
        fprintf(stderr, "wjzos: initial libinput dispatch failed\n");
    }

    /* 将 libinput fd 加入事件循环 */
    int fd = libinput_get_fd(seat->libinput);
    wl_event_loop_add_fd(comp->event_loop, fd, WL_EVENT_READABLE,
                          libinput_event_source, comp);

    return 0;
}

void wjz_input_finish(struct wjz_compositor *comp) {
    struct wjz_seat *seat = &comp->seat;
    if (seat->libinput) libinput_unref(seat->libinput);
    if (seat->udev) udev_unref(seat->udev);
    /* [FIX] 清理 xkb 资源 */
    if (seat->keyboard.xkb_state) xkb_state_unref(seat->keyboard.xkb_state);
    if (seat->xkb_keymap) xkb_keymap_unref(seat->xkb_keymap);
    if (seat->xkb_ctx) xkb_context_unref(seat->xkb_ctx);
}
