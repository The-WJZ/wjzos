/*
 * WJZOS — 窗口管理器
 * surface 命中测试、焦点管理、窗口排列
 */
#include "compositor.h"
#include "safety.h"
#include <string.h>
#include "xdg-shell-server-protocol.h"

/* 查找指定坐标下的 surface（从上到下） */
void wjz_wm_surface_at(struct wjz_compositor *comp, double x, double y,
                        struct wjz_surface **out, double *sx, double *sy) {
    *out = NULL;

    /* 反向遍历（最上面的先检查） */
    struct wjz_surface *surf;
    wl_list_for_each_reverse(surf, &comp->surfaces, link) {
        if (!surf->mapped || !surf->current.buffer) continue;

        int w = surf->current.buffer->width;
        int h = surf->current.buffer->height;

        /* 检查几何区域 */
        int gx = surf->x;
        int gy = surf->y;
        if (surf->toplevel && surf->toplevel->geometry.w > 0) {
            gx += surf->toplevel->geometry.x;
            gy += surf->toplevel->geometry.y;
            w = surf->toplevel->geometry.w;
            h = surf->toplevel->geometry.h;
        }

        if (x >= gx && x < gx + w && y >= gy && y < gy + h) {
            *out = surf;
            *sx = x - gx;
            *sy = y - gy;
            return;
        }
    }
}

struct wjz_toplevel *wjz_wm_find_toplevel(struct wjz_compositor *comp, const char *app_id) {
    struct wjz_toplevel *toplevel;
    wl_list_for_each(toplevel, &comp->toplevels, link) {
        if (toplevel->app_id && strcmp(toplevel->app_id, app_id) == 0) {
            return toplevel;
        }
    }
    return NULL;
}

void wjz_wm_focus_toplevel(struct wjz_compositor *comp, struct wjz_toplevel *toplevel) {
    WJZ_RETURN_IF_NULL(comp);
    WJZ_RETURN_IF_NULL(toplevel);
    WJZ_RETURN_IF_NULL(toplevel->surface);
    WJZ_RETURN_IF_NULL(toplevel->resource);

    /* 防御：已经是焦点，避免重复操作 */
    if (toplevel->activated) return;
    /* 取消当前焦点 */
    struct wjz_toplevel *old;
    wl_list_for_each(old, &comp->toplevels, link) {
        if (old->activated) {
            old->activated = false;
            /* 发送 deactivated 状态 */
            struct wl_array states;
            wl_array_init(&states);
            uint32_t serial = wl_display_next_serial(comp->display);
            xdg_toplevel_send_configure(old->resource, 0, 0, &states);
            xdg_surface_send_configure(old->surface->resource, serial);
            wl_array_release(&states);
        }
    }

    /* 设置新焦点 */
    toplevel->activated = true;
    struct wl_array states;
    wl_array_init(&states);
    uint32_t *s = wl_array_add(&states, sizeof(uint32_t));
    *s = XDG_TOPLEVEL_STATE_ACTIVATED;
    uint32_t serial = wl_display_next_serial(comp->display);
    xdg_toplevel_send_configure(toplevel->resource, 0, 0, &states);
    xdg_surface_send_configure(toplevel->surface->resource, serial);
    wl_array_release(&states);

    /* 更新键盘焦点 */
    wjz_keyboard_set_focus(&comp->seat.keyboard, toplevel->surface);

    /* 移到 surface 列表顶部 */
    wl_list_remove(&toplevel->surface->link);
    wl_list_insert(&comp->surfaces, &toplevel->surface->link);
}

void wjz_wm_init(struct wjz_compositor *comp) {
    wl_list_init(&comp->toplevels);
}

/* ── 窗口排列（最大化/全屏状态同步） ── */
void wjz_wm_arrange(struct wjz_compositor *comp) {
    WJZ_RETURN_IF_NULL(comp);
    struct wjz_output *output = NULL;
    if (wl_list_empty(&comp->outputs)) return;
    output = wl_container_of(comp->outputs.next, output, link);

    /* 防御：输出尺寸无效 */
    if (output->width <= 0 || output->height <= 0) return;

    struct wjz_toplevel *toplevel;
    wl_list_for_each(toplevel, &comp->toplevels, link) {
        if (!toplevel->surface->mapped) continue;

        if (toplevel->fullscreen) {
            /* 全屏：占满整个输出 */
            toplevel->surface->x = 0;
            toplevel->surface->y = 0;
            toplevel->width = output->width;
            toplevel->height = output->height;
        } else if (toplevel->maximized) {
            /* 最大化：占满输出（保留装饰空间） */
            toplevel->surface->x = 0;
            toplevel->surface->y = 0;
            toplevel->width = output->width;
            toplevel->height = output->height;
        }
        /* 其他状态（浮动）保持客户端指定的位置和大小 */
    }
}
