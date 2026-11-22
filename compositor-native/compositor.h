/*
 * WJZOS Native Compositor — 核心数据结构
 * 完全自研，不依赖 wlroots，直接操作 DRM/GBM/EGL/libinput
 */
#pragma once

#include <wayland-server.h>
#include <wayland-server-protocol.h>
#include <drm_fourcc.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <gbm.h>
#include <libinput.h>
#include <xkbcommon/xkbcommon.h>
#include <stdbool.h>
#include <stdint.h>
#include <pixman.h>
#include <xf86drmMode.h>

/* ── 前向声明 ── */
struct wjz_compositor;
struct wjz_output;
struct wjz_seat;
struct wjz_surface;
struct wjz_buffer;
struct wjz_toplevel;
struct wjz_popup;

/* ── DRM 输出 ── */
struct wjz_output {
    struct wjz_compositor  *comp;
    uint32_t                crtc_id;
    uint32_t                connector_id;
    uint32_t                mode_blob;
    int                     width, height;
    int                     refresh; /* mHz */
    uint32_t                current_fb_id;
    struct gbm_surface     *gbm_surface;
    EGLSurface              egl_surface;
    /* 前一帧的 BO/FB，用于延迟释放（Fix: 每帧泄漏） */
    struct gbm_bo          *prev_bo;
    uint32_t                prev_fb_id;
    struct wl_list          link; /* comp->outputs */
    struct wl_global       *global;
};

/* ── GBM 帧缓冲 ── */
struct wjz_gbm_bo {
    struct gbm_bo      *bo;
    uint32_t            fb_id;
    uint32_t            stride;
    uint32_t            handle;
};

/* ── SHM 格式 ── */
struct wjz_shm_format {
    uint32_t            wl_format;   /* WL_SHM_FORMAT_* */
    uint32_t            drm_format;  /* DRM_FORMAT_* */
    int                 bpp;
    bool                has_alpha;
};

/* ── 通用 Buffer（必须在 wjz_shm_buffer / wjz_dmabuf_buffer 之前定义） ── */
struct wjz_buffer {
    struct wl_resource     *resource;
    struct wjz_surface     *surface;
    int                     width, height;
    bool                    released;
    void                  (*destroy)(struct wjz_buffer *buf);
    bool                  (*apply)(struct wjz_buffer *buf, struct wjz_surface *surf);
};

/* ── SHM Buffer ── */
struct wjz_shm_buffer {
    struct wjz_buffer       base;       /* 继承 */
    int                     fd;
    void                   *data;
    size_t                  size;
    int                     width, height, stride;
    uint32_t                format;
    struct wjz_shm_pool    *pool;
};

/* ── DMA-BUF Buffer ── */
struct wjz_dmabuf_buffer {
    struct wjz_buffer       base;
    int                     plane_count;
    int                     fds[4];
    uint32_t                strides[4];
    uint32_t                offsets[4];
    uint64_t                modifier;
    uint32_t                format;
    int                     width, height;
    EGLImageKHR             egl_image;
    GLuint                  texture;
};

/* ── Surface 状态 (double-buffered) ── */
struct wjz_surface_state {
    struct wjz_buffer      *buffer;
    int32_t                 sx, sy;         /* buffer offset */
    pixman_region32_t       damage;
    pixman_region32_t       opaque;
    pixman_region32_t       input;
    struct wl_list          frame_callbacks;
    int                     transform;
    int                     scale;
    /* 附加的子 surface 列表 */
    struct wl_list          subsurfaces;
};

/* ── Wayland Surface ── */
struct wjz_surface {
    struct wl_resource     *resource;
    struct wjz_compositor  *comp;
    struct wjz_surface_state current;
    struct wjz_surface_state pending;
    /* 关联角色 */
    struct wjz_toplevel    *toplevel;  /* xdg_toplevel */
    struct wjz_popup       *popup;     /* xdg_popup */
    struct wl_list          sub_surfaces;  /* wl_subsurface 链表 */
    /* 可见性 */
    bool                    mapped;
    int                     x, y;       /* 全局位置 */
    /* 纹理缓存 */
    GLuint                  texture;
    bool                    texture_dirty;
    struct wl_list          link;       /* comp->surfaces */
};

/* ── XDG Toplevel ── */
struct wjz_toplevel {
    struct wl_resource     *resource;
    struct wjz_surface     *surface;
    /* 状态 */
    char                   *title;
    char                   *app_id;
    bool                    maximized;
    bool                    fullscreen;
    bool                    minimized;
    bool                    resizing;
    bool                    activated;
    bool                    tiled_left, tiled_right, tiled_top, tiled_bottom;
    /* 尺寸 */
    int32_t                 width, height;
    int32_t                 min_width, min_height;
    int32_t                 max_width, max_height;
    int32_t                 bounds_w, bounds_h;
    /* 窗口几何 */
    struct {
        int32_t x, y, w, h;
    } geometry;
    /* 配置序列号 */
    uint32_t                configure_serial;
    struct wl_list          link; /* comp->toplevels */
};

/* ── XDG Popup ── */
struct wjz_popup {
    struct wl_resource     *resource;
    struct wjz_surface     *surface;
    struct wjz_surface     *parent;
    struct wjz_seat        *seat;
    /* 位置 */
    int32_t                 x, y;
    /* grab */
    struct wl_resource     *grab_seat;
    uint32_t                serial;
    struct wl_list          link;
};

/* ── Subsurface ── */
struct wjz_subsurface {
    struct wl_resource     *resource;
    struct wjz_surface     *surface;
    struct wjz_surface     *parent;
    int32_t                 x, y;
    bool                    sync;
    bool                    desync;
    struct wl_list          link;       /* parent->sub_surfaces */
    struct wl_list          pending_link;
};

/* ── 键盘 ── */
struct wjz_keyboard {
    struct wl_list          resources;  /* wl_resource 链表 */
    struct xkb_keymap      *keymap;
    struct xkb_state       *xkb_state;
    struct xkb_context     *xkb_ctx;
    struct xkb_compose_table *compose_table;
    xkb_mod_mask_t          depressed_mods;
    xkb_mod_mask_t          latched_mods;
    xkb_mod_mask_t          locked_mods;
    xkb_layout_index_t      group;
    uint32_t                key_repeat_rate;
    uint32_t                key_repeat_delay;
    struct wjz_surface     *focus;
    uint32_t                focus_serial;
};

/* ── 指针 ── */
struct wjz_pointer {
    struct wl_list          resources;
    struct wjz_surface     *focus;
    uint32_t                focus_serial;
    double                  x, y;
    /* 光标 */
    struct wjz_surface     *cursor_surface;
    uint32_t                cursor_serial;
    int                     hotspot_x, hotspot_y;
    /* 按钮状态 */
    uint32_t                button_count;
};

/* ── 触摸 ── */
struct wjz_touch {
    struct wl_list          resources;
    struct wjz_surface     *focus;
    uint32_t                focus_serial;
    /* 活跃触摸点 */
    struct {
        int32_t     id;
        double      x, y;
        struct wjz_surface *surface;
        bool        active;
    } points[10];
    int                     point_count;
    uint32_t                last_slot;
};

/* ── Seat ── */
struct wjz_seat {
    struct wl_global       *global;
    struct wl_list          resources;
    struct wjz_compositor  *comp;
    char                   *name;
    uint32_t                capabilities; /* WL_SEAT_CAPABILITY_* */
    uint32_t                serial;
    struct wjz_keyboard     keyboard;
    struct wjz_pointer      pointer;
    struct wjz_touch        touch;
    /* libinput */
    struct libinput        *libinput;
    struct udev            *udev;
    /* xkb */
    struct xkb_context     *xkb_ctx;
    struct xkb_keymap      *xkb_keymap;
    /* 鼠标加速 */
    double                  pointer_accel;
};

/* ── 动画类型 ── */
enum wjz_animation_type {
    WJZ_ANIM_NONE = 0,
    WJZ_ANIM_OPEN,          /* 窗口打开 */
    WJZ_ANIM_CLOSE,         /* 窗口关闭 */
    WJZ_ANIM_FOCUS_GAIN,    /* 获得焦点 */
    WJZ_ANIM_FOCUS_LOSE,    /* 失去焦点 */
    WJZ_ANIM_MOVE,          /* 窗口移动 */
    WJZ_ANIM_RESIZE,        /* 窗口调整大小 */
};

/* ── 缓动函数 ── */
enum wjz_ease {
    WJZ_EASE_LINEAR = 0,
    WJZ_EASE_OUT_CUBIC,     /* 减速 */
    WJZ_EASE_OUT_BACK,      /* 弹性减速 */
    WJZ_EASE_IN_OUT_CUBIC,  /* 先加速后减速 */
};

/* ── 动画实例 ── */
struct wjz_animation {
    enum wjz_animation_type type;
    enum wjz_ease           ease;
    struct wjz_surface     *surface;
    /* 时间 */
    uint32_t                start_ms;
    uint32_t                duration_ms;
    /* 起始/目标值 */
    float                   from_x, from_y;
    float                   to_x, to_y;
    float                   from_w, from_h;
    float                   to_w, to_h;
    float                   from_alpha, to_alpha;
    /* 当前插值结果 */
    float                   cur_x, cur_y;
    float                   cur_w, cur_h;
    float                   cur_alpha;
    bool                    active;
    struct wl_list          link; /* comp->animations */
};

/* ── 交互式操作状态 ── */
enum wjz_grab_mode {
    WJZ_GRAB_NONE = 0,
    WJZ_GRAB_MOVE,
    WJZ_GRAB_RESIZE,
    WJZ_GRAB_POPUP,
};

struct wjz_grab {
    enum wjz_grab_mode     mode;
    struct wjz_toplevel    *toplevel;
    struct wjz_popup       *popup;
    /* 移动 */
    double                  grab_x, grab_y;    /* 鼠标按下时的全局坐标 */
    double                  origin_x, origin_y; /* 窗口原始位置 */
    /* 调整大小 */
    uint32_t                resize_edges;       /* xdg_toplevel edges */
    double                  resize_origin_w, resize_origin_h;
    bool                    active;
};

/* ── 合成器主结构 ── */
struct wjz_compositor {
    struct wl_display      *display;
    struct wl_event_loop   *event_loop;
    /* DRM */
    int                     drm_fd;
    drmModeRes             *drm_res;
    drmModeConnector       *connector;
    drmModeCrtc            *crtc;
    drmModeModeInfo         mode;
    /* GBM */
    struct gbm_device      *gbm_device;
    /* EGL */
    EGLDisplay              egl_display;
    EGLContext              egl_context;
    EGLConfig               egl_config;
    /* OpenGL */
    GLuint                  program;
    GLuint                  vbo;
    GLint                   proj_uniform;
    GLint                   tex_uniform;
    GLint                   alpha_uniform;
    /* 输出 */
    struct wl_list          outputs;
    /* Surface 管理 */
    struct wl_list          surfaces;
    struct wl_list          toplevels;
    /* 输入 */
    struct wjz_seat         seat;
    /* Wayland globals */
    struct wl_global       *compositor_global;
    struct wl_global       *shm_global;
    struct wl_global       *subcompositor_global;
    struct wl_global       *xdg_shell_global;
    struct wl_global       *dmabuf_global;
    struct wl_global       *layer_shell_global;
    /* 动画系统 */
    struct wl_list          animations;
    uint32_t                animation_counter;
    /* 交互式操作 */
    struct wjz_grab         grab;
    /* 运行状态 */
    bool                    running;
    /* 配置 */
    int                     cursor_size;
    double                  touch_border_threshold;
    bool                    tap_to_click;
};

/* ── 渲染顶点 ── */
struct wjz_vertex {
    float x, y;     /* 位置 */
    float u, v;     /* 纹理坐标 */
};

/* ── 函数声明 ── */

/* drm.c */
int  wjz_drm_init(struct wjz_compositor *comp);
void wjz_drm_finish(struct wjz_compositor *comp);
int  wjz_drm_page_flip(struct wjz_output *output);

/* gbm.c */
int  wjz_gbm_init(struct wjz_compositor *comp);
void wjz_gbm_finish(struct wjz_compositor *comp);
struct wjz_gbm_bo *wjz_gbm_get_fb(struct wjz_output *output);

/* renderer.c */
int  wjz_renderer_init(struct wjz_compositor *comp);
void wjz_renderer_finish(struct wjz_compositor *comp);
void wjz_renderer_begin(struct wjz_output *output);
void wjz_renderer_end(struct wjz_output *output);
void wjz_renderer_draw_surface(struct wjz_surface *surf, int x, int y);
GLuint wjz_renderer_create_texture_from_shm(int width, int height, int stride, uint32_t format, const void *data);
GLuint wjz_renderer_create_texture_from_dmabuf(struct wjz_dmabuf_buffer *buf);

/* input.c */
int  wjz_input_init(struct wjz_compositor *comp);
void wjz_input_finish(struct wjz_compositor *comp);
void wjz_input_dispatch(struct wjz_compositor *comp);

/* protocols/xdg-shell.c */
void wjz_xdg_shell_init(struct wjz_compositor *comp);
void wjz_xdg_shell_finish(struct wjz_compositor *comp);

/* protocols/layer-shell.c */
void wjz_layer_shell_init(struct wjz_compositor *comp);

/* protocols/wl-shm.c */
void wjz_shm_init(struct wjz_compositor *comp);

/* protocols/wl-seat.c */
void wjz_seat_init(struct wjz_compositor *comp);
void wjz_seat_finish(struct wjz_compositor *comp);
void wjz_keyboard_send_keymap(struct wjz_keyboard *kb, struct wl_resource *resource);
void wjz_keyboard_send_modifiers(struct wjz_keyboard *kb, uint32_t serial);
void wjz_keyboard_send_key(struct wjz_keyboard *kb, uint32_t serial, uint32_t time, uint32_t key, uint32_t state);
void wjz_keyboard_set_focus(struct wjz_keyboard *kb, struct wjz_surface *surf);
void wjz_pointer_send_enter(struct wjz_pointer *ptr, uint32_t serial, struct wjz_surface *surf, double x, double y);
void wjz_pointer_send_leave(struct wjz_pointer *ptr, uint32_t serial, struct wjz_surface *surf);
void wjz_pointer_send_motion(struct wjz_pointer *ptr, uint32_t time, double x, double y);
void wjz_pointer_send_button(struct wjz_pointer *ptr, uint32_t serial, uint32_t time, uint32_t button, uint32_t state);
void wjz_pointer_send_axis(struct wjz_pointer *ptr, uint32_t time, uint32_t axis, double value);
void wjz_pointer_set_focus(struct wjz_pointer *ptr, struct wjz_surface *surf, double x, double y);
void wjz_touch_send_down(struct wjz_touch *touch, uint32_t serial, uint32_t time, struct wjz_surface *surf, int32_t id, double x, double y);
void wjz_touch_send_up(struct wjz_touch *touch, uint32_t serial, uint32_t time, int32_t id);
void wjz_touch_send_motion(struct wjz_touch *touch, uint32_t time, int32_t id, double x, double y);
void wjz_touch_send_frame(struct wjz_touch *touch);
void wjz_touch_send_cancel(struct wjz_touch *touch);

/* protocols/wl-compositor.c */
void wjz_compositor_protocol_init(struct wjz_compositor *comp);

/* protocols/dmabuf.c */
void wjz_dmabuf_init(struct wjz_compositor *comp);

/* protocols/subcompositor.c */
void wjz_subcompositor_init(struct wjz_compositor *comp);

/* wm.c */
void wjz_wm_init(struct wjz_compositor *comp);
void wjz_wm_surface_at(struct wjz_compositor *comp, double x, double y, struct wjz_surface **out, double *sx, double *sy);
struct wjz_toplevel *wjz_wm_find_toplevel(struct wjz_compositor *comp, const char *app_id);
void wjz_wm_focus_toplevel(struct wjz_compositor *comp, struct wjz_toplevel *toplevel);
void wjz_wm_arrange(struct wjz_compositor *comp);

/* animation.c */
void wjz_animation_init(struct wjz_compositor *comp);
void wjz_animation_update(struct wjz_compositor *comp, uint32_t now_ms);
bool wjz_animation_is_animating(struct wjz_compositor *comp);
void wjz_animation_start(struct wjz_compositor *comp, struct wjz_surface *surf,
                          enum wjz_animation_type type, uint32_t duration_ms);
void wjz_animation_cancel(struct wjz_compositor *comp, struct wjz_surface *surf);
float wjz_ease_apply(enum wjz_ease ease, float t);
bool wjz_animation_get_state(struct wjz_compositor *comp, struct wjz_surface *surf,
                              float *x, float *y, float *w, float *h, float *alpha);

/* grab.c (逻辑在 xdg-shell.c 中) */
void wjz_grab_begin_move(struct wjz_compositor *comp, struct wjz_toplevel *toplevel,
                          double cursor_x, double cursor_y);
void wjz_grab_begin_resize(struct wjz_compositor *comp, struct wjz_toplevel *toplevel,
                            uint32_t edges, double cursor_x, double cursor_y);
void wjz_grab_begin_popup(struct wjz_compositor *comp, struct wjz_popup *popup,
                           struct wl_resource *seat_resource, uint32_t serial);
void wjz_grab_pointer_motion(struct wjz_compositor *comp, double x, double y);
void wjz_grab_pointer_button(struct wjz_compositor *comp, uint32_t button, uint32_t state);
void wjz_grab_end(struct wjz_compositor *comp);
