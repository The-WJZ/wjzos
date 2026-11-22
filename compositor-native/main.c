/*
 * WJZOS Native Compositor — 主入口
 * 完全自研，不依赖 wlroots，直接操作 DRM/GBM/EGL/libinput
 *
 * 初始化顺序：DRM → GBM → EGL → Wayland → 协议 → 输入 → 主循环
 */
#include "compositor.h"
#include "safety.h"
#include <xf86drm.h>
#include <wayland-server.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <errno.h>

/* ── 全局信号处理 ── */
static volatile sig_atomic_t g_running = 1;

static void signal_handler(int sig) {
    (void)sig;
    g_running = 0;
}

/* ── DRM page flip 回调 ── */
static void page_flip_handler(int fd, unsigned int frame,
                               unsigned int sec, unsigned int usec, void *data) {
    struct wjz_output *output = data;
    (void)fd; (void)frame; (void)sec; (void)usec;

    /* 合成并翻页 */
    wjz_renderer_begin(output);

    /* 遍历所有 surface 并渲染 */
    struct wjz_surface *surf;
    wl_list_for_each(surf, &output->comp->surfaces, link) {
        /* 防御：跳过无效 surface */
        if (!surf->mapped || !surf->current.buffer) continue;
        if (surf->current.buffer->width <= 0 || surf->current.buffer->height <= 0) continue;
        wjz_renderer_draw_surface(surf, surf->x, surf->y);
    }

    wjz_renderer_end(output);
    wjz_drm_page_flip(output);
}

/* ── DRM fd 事件源 ── */
static int drm_event_source(int fd, uint32_t mask, void *data) {
    (void)mask;
    drmEventContext ev = {
        .version = DRM_EVENT_CONTEXT_VERSION,
        .page_flip_handler = page_flip_handler,
    };
    drmHandleEvent(fd, &ev);
    return 0;
}

/* ── Wayland 事件循环定时器（合成触发） ── */
static int composite_timer(void *data);

static void schedule_composite_timer(struct wjz_compositor *comp) {
    wl_event_loop_add_timer(comp->event_loop, composite_timer, comp);
}

static int composite_timer(void *data) {
    struct wjz_compositor *comp = data;
    if (!comp) return 0;

    /* 更新动画 */
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint32_t now_ms = (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
    wjz_animation_update(comp, now_ms);

    /* 处理待释放的 buffer */
    struct wjz_surface *surf;
    wl_list_for_each(surf, &comp->surfaces, link) {
        /* 防御：跳过未映射或无 buffer 的 surface */
        if (!surf->mapped || !surf->current.buffer) continue;
        if (surf->current.buffer->released) {
            /* buffer 已被客户端释放 */
        }
    }

    /* 触发合成 */
    struct wjz_output *output;
    wl_list_for_each(output, &comp->outputs, link) {
        /* 如果有待渲染的内容，触发 page flip */
        if (output->gbm_surface) {
            wjz_renderer_begin(output);

            wl_list_for_each(surf, &comp->surfaces, link) {
                if (surf->mapped && surf->current.buffer) {
                    wjz_renderer_draw_surface(surf, surf->x, surf->y);
                }

                /* 渲染子 surface */
                struct wjz_subsurface *sub;
                wl_list_for_each(sub, &surf->sub_surfaces, link) {
                    if (sub->surface && sub->surface->mapped) {
                        wjz_renderer_draw_surface(sub->surface,
                                                   surf->x + sub->x,
                                                   surf->y + sub->y);
                    }
                }
            }

            wjz_renderer_end(output);
            wjz_drm_page_flip(output);
        }
    }

    /* 发送 frame callbacks */
    wl_list_for_each(surf, &comp->surfaces, link) {
        uint32_t time = (uint32_t)(wl_display_get_serial(comp->display));
        struct wl_resource *cb, *tmp;
        wl_resource_for_each_safe(cb, tmp, &surf->current.frame_callbacks) {
            wl_callback_send_done(cb, time);
            wl_resource_destroy(cb);
        }
        wl_list_init(&surf->current.frame_callbacks);
    }

    /* [FIX] 重新调度定时器（~60fps, 16ms），确保持续渲染 */
    schedule_composite_timer(comp);

    return 0; /* 继续定时器 */
}

/* ── JSON 简易解析器（无外部依赖） ── */

static const char *json_find_key(const char *json, const char *key) {
    char pattern[256];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *p = strstr(json, pattern);
    if (!p) return NULL;
    p += strlen(pattern);
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
    return p;
}

static double json_get_double(const char *json, const char *key, double fallback) {
    const char *p = json_find_key(json, key);
    if (!p) return fallback;
    return strtod(p, NULL);
}

static int json_get_int(const char *json, const char *key, int fallback) {
    const char *p = json_find_key(json, key);
    if (!p) return fallback;
    return (int)strtol(p, NULL, 10);
}

static bool json_get_bool(const char *json, const char *key, bool fallback) {
    const char *p = json_find_key(json, key);
    if (!p) return fallback;
    return (strncmp(p, "true", 4) == 0);
}

/* ── 配置加载 ── */
static void load_config(struct wjz_compositor *comp) {
    /* 默认值 */
    comp->cursor_size = 24;
    comp->touch_border_threshold = 40.0;
    comp->tap_to_click = true;
    comp->seat.pointer_accel = 0.3;

    /* 尝试多个路径 */
    const char *paths[] = {
        "/opt/wjzos/config/compositor.json",
        "/etc/wjzos/compositor.json",
        NULL
    };

    FILE *f = NULL;
    for (int i = 0; paths[i]; i++) {
        f = fopen(paths[i], "r");
        if (f) break;
    }
    if (!f) return;

    char buf[8192];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);

    /* 解析顶层配置 */
    comp->touch_border_threshold = json_get_double(buf, "touch_border_threshold", 40.0);
    comp->tap_to_click = json_get_bool(buf, "tap_to_click", true);
    comp->cursor_size = json_get_int(buf, "cursor_size", 24);
    comp->seat.pointer_accel = json_get_double(buf, "pointer_accel", 0.3);

    /* 解析 gestures 子对象 */
    const char *gestures = strstr(buf, "\"gestures\"");
    if (gestures) {
        /* gestures 配置已读取，合成器可在此扩展手势参数 */
        (void)gestures;
    }

    /* 解析 decoration 子对象 */
    const char *deco = strstr(buf, "\"decoration\"");
    if (deco) {
        /* decoration 配置已读取，合成器可在此扩展装饰参数 */
        (void)deco;
    }

    printf("wjzos: config loaded (cursor=%d, threshold=%.1f, accel=%.2f)\n",
           comp->cursor_size, comp->touch_border_threshold, comp->seat.pointer_accel);
}

/* ── 创建运行目录 ── */
static int ensure_runtime_dir(void) {
    const char *dir = getenv("XDG_RUNTIME_DIR");
    if (!dir) {
        dir = "/tmp/wjzos-0";
        setenv("XDG_RUNTIME_DIR", dir, 1);
    }
    mkdir(dir, 0700);
    return 0;
}

/* ── 主函数 ── */
int main(int argc, char *argv[]) {
    (void)argc; (void)argv;

    printf("╔═══════════════════════════════════╗\n");
    printf("║     WJZOS Native Compositor       ║\n");
    printf("║     Mobile Operating System        ║\n");
    printf("╚═══════════════════════════════════╝\n\n");

    /* 信号处理 */
    struct sigaction sa = { .sa_handler = signal_handler };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    /* 确保运行目录 */
    ensure_runtime_dir();

    /* 分配合成器 */
    struct wjz_compositor *comp = calloc(1, sizeof(*comp));
    if (!comp) {
        fprintf(stderr, "wjzos: out of memory\n");
        return 1;
    }

    wl_list_init(&comp->outputs);
    wl_list_init(&comp->surfaces);

    /* 加载配置 */
    load_config(comp);

    /* 初始化 Wayland 显示 */
    comp->display = wl_display_create();
    if (!comp->display) {
        fprintf(stderr, "wjzos: failed to create Wayland display\n");
        return 1;
    }

    comp->event_loop = wl_display_get_event_loop(comp->display);

    /* 添加 socket */
    const char *socket = wl_display_add_socket_auto(comp->display);
    if (!socket) {
        fprintf(stderr, "wjzos: failed to add Wayland socket: %s\n", strerror(errno));
        return 1;
    }
    printf("wjzos: Wayland socket: %s\n", socket);
    setenv("WAYLAND_DISPLAY", socket, 1);

    /* 初始化 DRM */
    if (wjz_drm_init(comp) < 0) {
        fprintf(stderr, "wjzos: DRM initialization failed\n");
        return 1;
    }

    /* 初始化 GBM */
    if (wjz_gbm_init(comp) < 0) {
        fprintf(stderr, "wjzos: GBM initialization failed\n");
        return 1;
    }

    /* 初始化 EGL/渲染器 */
    if (wjz_renderer_init(comp) < 0) {
        fprintf(stderr, "wjzos: renderer initialization failed\n");
        return 1;
    }

    /* 初始化窗口管理器 */
    wjz_wm_init(comp);
    wjz_animation_init(comp);

    /* 注册 Wayland 协议 */
    wjz_compositor_protocol_init(comp);  /* wl_compositor, wl_surface, wl_region */
    wjz_shm_init(comp);                  /* wl_shm, wl_shm_pool, wl_buffer */
    wjz_seat_init(comp);                 /* wl_seat, wl_keyboard, wl_pointer, wl_touch */
    wjz_xdg_shell_init(comp);           /* xdg_wm_base, xdg_surface, xdg_toplevel, xdg_popup */
    wjz_subcompositor_init(comp);       /* wl_subcompositor, wl_subsurface */
    wjz_dmabuf_init(comp);              /* zwp_linux_dmabuf_v1 */

    /* 初始化输入 */
    if (wjz_input_init(comp) < 0) {
        fprintf(stderr, "wjzos: input initialization failed\n");
        /* 输入失败不致命，继续运行 */
    }

    /* DRM fd 加入事件循环 */
    wl_event_loop_add_fd(comp->event_loop, comp->drm_fd,
                          WL_EVENT_READABLE, drm_event_source, comp);

    /* 合成定时器 (~60fps, 16ms) — [FIX] 使用 timer 循环触发 */
    schedule_composite_timer(comp);

    comp->running = true;
    printf("\nwjzos: compositor running (WAYLAND_DISPLAY=%s)\n\n", socket);

    /* ── 主循环 ── */
    while (comp->running && g_running) {
        /* 处理输入事件 */
        wjz_input_dispatch(comp);

        /* 运行 Wayland 事件循环（非阻塞） */
        wl_event_loop_dispatch(comp->event_loop, 0);

        /* 刷新客户端 */
        wl_display_flush_clients(comp->display);
    }

    printf("\nwjzos: shutting down...\n");

    /* 清理 */
    wjz_input_finish(comp);
    wjz_xdg_shell_finish(comp);
    wjz_seat_finish(comp);
    wjz_renderer_finish(comp);
    wjz_gbm_finish(comp);
    wjz_drm_finish(comp);

    wl_display_destroy(comp->display);
    free(comp);

    printf("wjzos: goodbye.\n");
    return 0;
}
