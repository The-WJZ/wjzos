/*
 * WJZOS Compositor — server.h
 *
 * Core compositor state.  Replaces Sway as the Wayland compositor
 * for WJZOS.  Built on wlroots for DRM/KMS, input, and protocol support.
 *
 * Architecture:
 *   DRM/GBM → wlroots backend → wlr_renderer → scene graph
 *   libinput → wlroots input → compositor dispatch
 *   Wayland protocols: xdg-shell, layer-shell, foreign-toplevel, presentation-time
 */

#ifndef WJZ_COMPOSITOR_SERVER_H
#define WJZ_COMPOSITOR_SERVER_H

#include <wayland-server.h>
#include <wlr/backend.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_drm.h>
#include <wlr/types/wlr_gamma_control_v1.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_output_management_v1.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_server_decoration.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_touch.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_activation_v1.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/types/wlr_xdg_foreign_v1.h>
#include <wlr/types/wlr_xdg_foreign_v2.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_fractional_scale_v1.h>

#include <xkbcommon/xkbcommon.h>

/* ── Forward declarations ── */
struct wjz_server;
struct wjz_output;
struct wjz_toplevel;

/* ── Toplevel (managed window) ── */
struct wjz_toplevel {
    struct wjz_server          *server;
    struct wlr_xdg_toplevel    *xdg_toplevel;
    struct wlr_scene_tree      *scene_tree;
    struct wlr_foreign_toplevel_handle_v1 *foreign_handle;

    struct wl_listener  map;
    struct wl_listener  unmap;
    struct wl_listener  destroy;
    struct wl_listener  request_move;
    struct wl_listener  request_resize;
    struct wl_listener  request_fullscreen;
    struct wl_listener  request_maximize;
    struct wl_listener  set_title;
    struct wl_listener  set_app_id;

    /* 悬浮窗支持 */
    gboolean     is_floating;       /* 是否为悬浮窗模式 */
    gboolean     is_windows_app;    /* 是否为 Windows (Wine) 应用 */
    int          float_x;           /* 悬浮窗 X 位置 */
    int          float_y;           /* 悬浮窗 Y 位置 */
    int          float_width;       /* 悬浮窗宽度 */
    int          float_height;      /* 悬浮窗高度 */

    struct wl_list      link;  /* server.toplevels */
};

/* ── Layer surface ── */
struct wjz_layer_surface {
    struct wjz_server              *server;
    struct wlr_layer_surface_v1    *layer_surface;
    struct wlr_scene_tree          *tree;

    struct wl_listener  map;
    struct wl_listener  unmap;
    struct wl_listener  destroy;
    struct wl_listener  new_popup;

    struct wl_list      link;
};

/* ── Output ── */
struct wjz_output {
    struct wjz_server        *server;
    struct wlr_output        *wlr_output;
    struct wlr_scene_output  *scene_output;

    struct wl_listener  frame;
    struct wl_listener  destroy;
    struct wl_listener  request_state;

    struct wl_list      link;  /* server.outputs */
};

/* ── Keyboard ── */
struct wjz_keyboard {
    struct wjz_server        *server;
    struct wlr_keyboard      *wlr_keyboard;

    struct wl_listener  key;
    struct wl_listener  modifiers;
    struct wl_listener  destroy;

    struct wl_list      link;
};

/* ── Touch point tracking ── */
struct wjz_touch_point {
    int32_t             touch_id;
    double              x, y;
    double              start_x, start_y;
    struct timespec     start_time;
    struct wl_list      link;
};

/* ── Server (compositor core) ── */
struct wjz_server {
    /* Wayland */
    struct wl_display           *wl_display;
    struct wl_event_loop        *wl_event_loop;

    /* wlroots core */
    struct wlr_backend          *backend;
    struct wlr_renderer         *renderer;
    struct wlr_allocator        *allocator;
    struct wlr_scene            *scene;
    struct wlr_scene_output_layout *scene_layout;

    /* Layout */
    struct wlr_output_layout    *output_layout;

    /* Protocols */
    struct wlr_xdg_shell                *xdg_shell;
    struct wlr_layer_shell_v1           *layer_shell;
    struct wlr_foreign_toplevel_manager_v1 *foreign_toplevel_mgr;
    struct wlr_xdg_activation_v1        *xdg_activation;
    struct wlr_idle_notifier_v1         *idle_notifier;
    struct wlr_idle_inhibit_manager_v1  *idle_inhibit;
    struct wlr_presentation             *presentation;
    struct wlr_gamma_control_manager_v1 *gamma_control;
    struct wlr_screencopy_manager_v1    *screencopy;
    struct wlr_data_device_manager      *data_device;
    struct wlr_primary_selection_v1_manager *primary_selection;
    struct wlr_subcompositor            *subcompositor;
    struct wlr_viewporter               *viewporter;
    struct wlr_fractional_scale_manager_v1 *frac_scale;
    struct wlr_xdg_decoration_manager_v1 *xdeco_mgr;
    struct wlr_drm_renderer             *drm_renderer;

    /* Input */
    struct wlr_cursor          *cursor;
    struct wlr_xcursor_manager *cursor_mgr;
    struct wlr_seat            *seat;

    /* State */
    struct wl_list  outputs;      /* wjz_output */
    struct wl_list  toplevels;    /* wjz_toplevel */
    struct wl_list  keyboards;    /* wjz_keyboard */
    struct wl_list  touch_points; /* wjz_touch_point */

    /* Config */
    char    *config_path;
    double   touch_border_threshold;  /* px, edge swipe detection */
    int      tap_to_click;
    double   pointer_accel;
    double   cursor_size;

    /* Signals */
    struct wl_listener  new_output;
    struct wl_listener  new_input;
    struct wl_listener  new_xdg_toplevel;
    struct wl_listener  new_layer_surface;
    struct wl_listener  cursor_motion;
    struct wl_listener  cursor_motion_absolute;
    struct wl_listener  cursor_button;
    struct wl_listener  cursor_axis;
    struct wl_listener  cursor_frame;
    struct wl_listener  cursor_touch_down;
    struct wl_listener  cursor_touch_up;
    struct wl_listener  cursor_touch_motion;
    struct wl_listener  cursor_touch_cancel;
    struct wl_listener  request_set_cursor;
    struct wl_listener  request_set_selection;
    struct wl_listener  request_set_primary_selection;
    struct wl_listener  new_toplevel_decoration;
};

/* ── Public API ── */
int  wjz_server_init(struct wjz_server *server);
void wjz_server_run(struct wjz_server *server);
void wjz_server_fini(struct wjz_server *server);

/* ── Output ── */
void wjz_output_create(struct wjz_server *server, struct wlr_output *output);
void wjz_output_set_power(struct wjz_output *output, bool on);

/* ── Input ── */
void wjz_input_init(struct wjz_server *server);
void wjz_keyboard_create(struct wjz_server *server, struct wlr_input_device *device);

/* ── Toplevel ── */
void wjz_toplevel_create(struct wjz_server *server, struct wlr_xdg_toplevel *toplevel);
void wjz_toplevel_focus(struct wjz_toplevel *toplevel);
struct wjz_toplevel *wjz_toplevel_at(struct wjz_server *server, double lx, double ly);

/* ── Layer shell ── */
void wjz_layer_surface_create(struct wjz_server *server,
                              struct wlr_layer_surface_v1 *surface);

/* ── Render helpers ── */
void wjz_render_output(struct wjz_output *output);

/* ── Gesture engine ── */
void wjz_gesture_init(struct wjz_server *server);
void wjz_gesture_touch_down(struct wjz_server *server, int32_t id, double x, double y);
void wjz_gesture_touch_up(struct wjz_server *server, int32_t id);
void wjz_gesture_touch_motion(struct wjz_server *server, int32_t id, double x, double y);

#endif /* WJZ_COMPOSITOR_SERVER_H */
