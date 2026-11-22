/*
 * WJZOS — wl_seat / wl_keyboard / wl_pointer / wl_touch 协议实现
 * 完整的输入事件转发：keymap、modifiers、cursor、触摸点
 */
#include "../compositor.h"
#include <wayland-server.h>
#include <wayland-server-protocol.h>
#include <xkbcommon/xkbcommon.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/mman.h>
#include <fcntl.h>

/* compat: wl_resource_get_display not in wayland-server 1.20 */
#ifndef wl_resource_get_display
static inline struct wl_display *compat_wl_resource_get_display(struct wl_resource *r) {
    struct wl_client *client = wl_resource_get_client(r);
    /* wl_client_get_display available since 1.20 */
    return wl_client_get_display(client);
}
#define wl_resource_get_display compat_wl_resource_get_display
#endif


static int os_create_anonymous_file(size_t size);

/* ── 键盘 ── */

static void keyboard_resource_destroy(struct wl_resource *resource) {
    wl_list_remove(wl_resource_get_link(resource));
}

void wjz_keyboard_send_keymap(struct wjz_keyboard *kb, struct wl_resource *resource) {
    if (!kb->keymap) return;

    char *keymap_str = xkb_keymap_get_as_string(kb->keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
    if (!keymap_str) return;

    size_t keymap_size = strlen(keymap_str) + 1;
    int fd = os_create_anonymous_file(keymap_size);
    if (fd < 0) {
        free(keymap_str);
        return;
    }

    void *data = mmap(NULL, keymap_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        close(fd);
        free(keymap_str);
        return;
    }

    memcpy(data, keymap_str, keymap_size);
    munmap(data, keymap_size);
    free(keymap_str);

    wl_keyboard_send_keymap(resource, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,
                            fd, keymap_size);
    close(fd);
}

void wjz_keyboard_send_modifiers(struct wjz_keyboard *kb, uint32_t serial) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &kb->resources) {
        wl_keyboard_send_modifiers(resource, serial,
                                    kb->depressed_mods,
                                    kb->latched_mods,
                                    kb->locked_mods,
                                    kb->group);
    }
}

void wjz_keyboard_send_key(struct wjz_keyboard *kb, uint32_t serial,
                           uint32_t time, uint32_t key, uint32_t state) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &kb->resources) {
        wl_keyboard_send_key(resource, serial, time, key, state);
    }
}

void wjz_keyboard_set_focus(struct wjz_keyboard *kb, struct wjz_surface *surf) {
    if (kb->focus == surf) return;

    uint32_t serial = wl_display_next_serial(kb->resources.prev ?
                         wl_resource_get_display(kb->resources.prev) : NULL);

    /* 离开旧 surface */
    if (kb->focus) {
        struct wl_resource *resource;
        wl_resource_for_each(resource, &kb->resources) {
            wl_keyboard_send_leave(resource, serial,
                                    kb->focus->resource);
        }
    }

    kb->focus = surf;

    /* 进入新 surface */
    if (surf) {
        struct wl_resource *resource;
        wl_resource_for_each(resource, &kb->resources) {
            wl_keyboard_send_enter(resource, serial,
                                    surf->resource,
                                    &surf->current.frame_callbacks /* 简化 */);
            /* 实际应该发送 keys 数组 */
        }
        wjz_keyboard_send_modifiers(kb, serial);
    }
}

static void keyboard_release(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static const struct wl_keyboard_interface keyboard_impl = {
    .release = keyboard_release,
};

/* ── 指针 ── */

void wjz_pointer_send_enter(struct wjz_pointer *ptr, uint32_t serial,
                            struct wjz_surface *surf, double x, double y) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &ptr->resources) {
        wl_pointer_send_enter(resource, serial, surf->resource,
                               wl_fixed_from_double(x), wl_fixed_from_double(y));
    }
}

void wjz_pointer_send_leave(struct wjz_pointer *ptr, uint32_t serial,
                            struct wjz_surface *surf) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &ptr->resources) {
        wl_pointer_send_leave(resource, serial, surf->resource);
    }
}

void wjz_pointer_send_motion(struct wjz_pointer *ptr, uint32_t time,
                             double x, double y) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &ptr->resources) {
        wl_pointer_send_motion(resource, time,
                                wl_fixed_from_double(x), wl_fixed_from_double(y));
    }
}

void wjz_pointer_send_button(struct wjz_pointer *ptr, uint32_t serial,
                             uint32_t time, uint32_t button, uint32_t state) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &ptr->resources) {
        wl_pointer_send_button(resource, serial, time, button, state);
    }
}

void wjz_pointer_send_axis(struct wjz_pointer *ptr, uint32_t time,
                           uint32_t axis, double value) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &ptr->resources) {
        wl_pointer_send_axis(resource, time, axis, wl_fixed_from_double(value));
    }
}

void wjz_pointer_set_focus(struct wjz_pointer *ptr, struct wjz_surface *surf,
                           double x, double y) {
    if (ptr->focus == surf) {
        /* 同一 surface 内移动，只发送 motion */
        if (surf) {
            uint32_t serial = wl_display_get_serial(
                wl_resource_get_display(surf->resource));
            wjz_pointer_send_motion(ptr, 0, x, y);
        }
        return;
    }

    uint32_t serial = wl_display_get_serial(
        wl_resource_get_display(surf ? surf->resource : ptr->focus->resource));

    /* 离开旧 surface */
    if (ptr->focus) {
        wjz_pointer_send_leave(ptr, serial, ptr->focus);
    }

    ptr->focus = surf;

    /* 进入新 surface */
    if (surf) {
        wjz_pointer_send_enter(ptr, serial, surf, x, y);
    }
}

/* 设置光标 */
static void pointer_set_cursor(struct wl_client *client, struct wl_resource *resource,
                               uint32_t serial, struct wl_resource *surface_resource,
                               int32_t hotspot_x, int32_t hotspot_y) {
    struct wjz_pointer *ptr = wl_resource_get_user_data(resource);
    struct wjz_surface *surf = NULL;
    if (surface_resource) {
        surf = wl_resource_get_user_data(surface_resource);
    }

    ptr->cursor_surface = surf;
    ptr->cursor_serial = serial;
    ptr->hotspot_x = hotspot_x;
    ptr->hotspot_y = hotspot_y;
}

static void pointer_release(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static const struct wl_pointer_interface pointer_impl = {
    .set_cursor = pointer_set_cursor,
    .release    = pointer_release,
};

/* ── 触摸 ── */

void wjz_touch_send_down(struct wjz_touch *touch, uint32_t serial, uint32_t time,
                         struct wjz_surface *surf, int32_t id, double x, double y) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &touch->resources) {
        wl_touch_send_down(resource, serial, time, surf->resource, id,
                            wl_fixed_from_double(x), wl_fixed_from_double(y));
    }
}

void wjz_touch_send_up(struct wjz_touch *touch, uint32_t serial,
                       uint32_t time, int32_t id) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &touch->resources) {
        wl_touch_send_up(resource, serial, time, id);
    }
}

void wjz_touch_send_motion(struct wjz_touch *touch, uint32_t time,
                           int32_t id, double x, double y) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &touch->resources) {
        wl_touch_send_motion(resource, time, id,
                              wl_fixed_from_double(x), wl_fixed_from_double(y));
    }
}

void wjz_touch_send_frame(struct wjz_touch *touch) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &touch->resources) {
        wl_touch_send_frame(resource);
    }
}

void wjz_touch_send_cancel(struct wjz_touch *touch) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &touch->resources) {
        wl_touch_send_cancel(resource);
    }
}

static void touch_release(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static const struct wl_touch_interface touch_impl = {
    .release = touch_release,
};

/* ── wl_seat ── */

static void seat_get_keyboard(struct wl_client *client, struct wl_resource *resource, uint32_t id) {
    struct wjz_seat *seat = wl_resource_get_user_data(resource);
    struct wjz_keyboard *kb = &seat->keyboard;

    struct wl_resource *kb_resource = wl_resource_create(client, &wl_keyboard_interface, 7, id);
    if (!kb_resource) {
        wl_client_post_no_memory(client);
        return;
    }

    wl_resource_set_implementation(kb_resource, &keyboard_impl, kb, keyboard_resource_destroy);
    wl_list_insert(&kb->resources, wl_resource_get_link(kb_resource));

    /* 立即发送 keymap */
    wjz_keyboard_send_keymap(kb, kb_resource);

    /* 发送 repeat info (协议版本 4+) */
    if (wl_resource_get_version(kb_resource) >= 4) {
        wl_keyboard_send_repeat_info(kb_resource, kb->key_repeat_rate, kb->key_repeat_delay);
    }
}

static void seat_get_pointer(struct wl_client *client, struct wl_resource *resource, uint32_t id) {
    struct wjz_seat *seat = wl_resource_get_user_data(resource);
    struct wjz_pointer *ptr = &seat->pointer;

    struct wl_resource *ptr_resource = wl_resource_create(client, &wl_pointer_interface, 7, id);
    if (!ptr_resource) {
        wl_client_post_no_memory(client);
        return;
    }

    wl_resource_set_implementation(ptr_resource, &pointer_impl, ptr, NULL);
    wl_list_insert(&ptr->resources, wl_resource_get_link(ptr_resource));
}

static void seat_get_touch(struct wl_client *client, struct wl_resource *resource, uint32_t id) {
    struct wjz_seat *seat = wl_resource_get_user_data(resource);
    struct wjz_touch *touch = &seat->touch;

    struct wl_resource *touch_resource = wl_resource_create(client, &wl_touch_interface, 6, id);
    if (!touch_resource) {
        wl_client_post_no_memory(client);
        return;
    }

    wl_resource_set_implementation(touch_resource, &touch_impl, touch, NULL);
    wl_list_insert(&touch->resources, wl_resource_get_link(touch_resource));
}

static void seat_release(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static const struct wl_seat_interface seat_impl = {
    .get_pointer  = seat_get_pointer,
    .get_keyboard = seat_get_keyboard,
    .get_touch    = seat_get_touch,
    .release      = seat_release,
};

static void seat_resource_destroy(struct wl_resource *resource) {
    wl_list_remove(wl_resource_get_link(resource));
}

static void seat_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wjz_seat *seat = data;

    struct wl_resource *resource = wl_resource_create(client, &wl_seat_interface, 7, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }

    wl_resource_set_implementation(resource, &seat_impl, seat, seat_resource_destroy);
    wl_list_insert(&seat->resources, wl_resource_get_link(resource));

    wl_seat_send_name(resource, seat->name);
    wl_seat_send_capabilities(resource, seat->capabilities);
}

/* ── 创建匿名文件(os_create_anonymous_file 辅助) ── */
static int os_create_anonymous_file(size_t size) {
    int fd = memfd_create("wjzos-keymap", MFD_CLOEXEC);
    if (fd < 0) return -1;
    if (ftruncate(fd, size) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* ── 初始化 ── */

static void init_xkb(struct wjz_seat *seat) {
    seat->xkb_ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!seat->xkb_ctx) return;

    /* 默认键图 */
    struct xkb_rule_names names = {
        .rules = "evdev",
        .model = "pc105",
        .layout = "us",
        .variant = "",
        .options = "",
    };

    seat->xkb_keymap = xkb_keymap_new_from_names(seat->xkb_ctx, &names,
                                                    XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!seat->xkb_keymap) {
        fprintf(stderr, "wjzos: failed to create xkb keymap\n");
        return;
    }

    seat->keyboard.keymap = seat->xkb_keymap;
    seat->keyboard.xkb_state = xkb_state_new(seat->xkb_keymap);
    seat->keyboard.xkb_ctx = seat->xkb_ctx;
    seat->keyboard.key_repeat_rate = 40;
    seat->keyboard.key_repeat_delay = 400;
}

void wjz_seat_init(struct wjz_compositor *comp) {
    struct wjz_seat *seat = &comp->seat;
    seat->comp = comp;
    seat->name = strdup("seat0");
    seat->capabilities = WL_SEAT_CAPABILITY_POINTER |
                         WL_SEAT_CAPABILITY_KEYBOARD |
                         WL_SEAT_CAPABILITY_TOUCH;
    seat->serial = 0;
    seat->pointer_accel = 0.3;

    wl_list_init(&seat->resources);
    wl_list_init(&seat->keyboard.resources);
    wl_list_init(&seat->pointer.resources);
    wl_list_init(&seat->touch.resources);

    init_xkb(seat);

    seat->global = wl_global_create(comp->display, &wl_seat_interface, 7,
                                     seat, seat_bind);
}

void wjz_seat_finish(struct wjz_compositor *comp) {
    struct wjz_seat *seat = &comp->seat;
    if (seat->keyboard.xkb_state) xkb_state_unref(seat->keyboard.xkb_state);
    if (seat->xkb_keymap) xkb_keymap_unref(seat->xkb_keymap);
    if (seat->xkb_ctx) xkb_context_unref(seat->xkb_ctx);
    free(seat->name);
}
