/*
 * WJZOS — 窗口动画系统
 * 打开/关闭/切换的过渡动画，60fps 缓动插值
 */
#include "compositor.h"
#include "safety.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ── 缓动函数 ── */

float wjz_ease_apply(enum wjz_ease ease, float t) {
    switch (ease) {
    case WJZ_EASE_LINEAR:
        return t;

    case WJZ_EASE_OUT_CUBIC:
        /* f(t) = 1 - (1 - t)^3 */
        return 1.0f - powf(1.0f - t, 3.0f);

    case WJZ_EASE_OUT_BACK:
        /* 弹性减速，略微超出再回弹 */
        {
            const float c1 = 1.70158f;
            const float c3 = c1 + 1.0f;
            return 1.0f + c3 * powf(t - 1.0f, 3.0f) + c1 * powf(t - 1.0f, 2.0f);
        }

    case WJZ_EASE_IN_OUT_CUBIC:
        /* 先加速后减速 */
        if (t < 0.5f)
            return 4.0f * t * t * t;
        else
            return 1.0f - powf(-2.0f * t + 2.0f, 3.0f) / 2.0f;

    default:
        return t;
    }
}

/* ── 初始化 ── */

void wjz_animation_init(struct wjz_compositor *comp) {
    wl_list_init(&comp->animations);
    comp->animation_counter = 0;
}

/* ── 开始动画 ── */

void wjz_animation_start(struct wjz_compositor *comp, struct wjz_surface *surf,
                          enum wjz_animation_type type, uint32_t duration_ms) {
    if (!comp || !surf) return;
    if (type == WJZ_ANIM_NONE) return;

    /* 取消该 surface 上的旧动画 */
    wjz_animation_cancel(comp, surf);

    struct wjz_animation *anim = calloc(1, sizeof(*anim));
    if (!anim) return;

    /* 使用单调时钟，不用 serial（serial 不是时间） */
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint32_t now = (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);

    anim->type = type;
    anim->surface = surf;
    anim->start_ms = now;
    anim->duration_ms = duration_ms > 0 ? duration_ms : 300;
    anim->active = true;

    /* 根据类型设置起始/目标值和缓动函数 */
    switch (type) {
    case WJZ_ANIM_OPEN:
        anim->ease = WJZ_EASE_OUT_BACK;
        anim->from_x = surf->x + 20;   /* 从右下方偏移 */
        anim->from_y = surf->y + 20;
        anim->to_x = surf->x;
        anim->to_y = surf->y;
        anim->from_w = 0.8f;           /* 从 80% 大小 */
        anim->from_h = 0.8f;
        anim->to_w = 1.0f;
        anim->to_h = 1.0f;
        anim->from_alpha = 0.0f;
        anim->to_alpha = 1.0f;
        break;

    case WJZ_ANIM_CLOSE:
        anim->ease = WJZ_EASE_IN_OUT_CUBIC;
        anim->from_x = surf->x;
        anim->from_y = surf->y;
        anim->to_x = surf->x - 10;
        anim->to_y = surf->y + 15;
        anim->from_w = 1.0f;
        anim->from_h = 1.0f;
        anim->to_w = 0.85f;
        anim->to_h = 0.85f;
        anim->from_alpha = 1.0f;
        anim->to_alpha = 0.0f;
        anim->duration_ms = 200;        /* 关闭更快 */
        break;

    case WJZ_ANIM_FOCUS_GAIN:
        anim->ease = WJZ_EASE_OUT_CUBIC;
        anim->from_alpha = 0.7f;
        anim->to_alpha = 1.0f;
        anim->from_w = 0.98f;
        anim->from_h = 0.98f;
        anim->to_w = 1.0f;
        anim->to_h = 1.0f;
        anim->duration_ms = 150;
        break;

    case WJZ_ANIM_FOCUS_LOSE:
        anim->ease = WJZ_EASE_OUT_CUBIC;
        anim->from_alpha = 1.0f;
        anim->to_alpha = 0.7f;
        anim->from_w = 1.0f;
        anim->from_h = 1.0f;
        anim->to_w = 0.98f;
        anim->to_h = 0.98f;
        anim->duration_ms = 150;
        break;

    case WJZ_ANIM_MOVE:
        anim->ease = WJZ_EASE_OUT_CUBIC;
        anim->from_x = surf->x;
        anim->from_y = surf->y;
        anim->to_x = surf->x;
        anim->to_y = surf->y;
        anim->from_alpha = 1.0f;
        anim->to_alpha = 1.0f;
        anim->from_w = 1.0f;
        anim->from_h = 1.0f;
        anim->to_w = 1.0f;
        anim->to_h = 1.0f;
        anim->duration_ms = 0;          /* 移动不需要动画，实时跟踪 */
        break;

    case WJZ_ANIM_RESIZE:
        anim->ease = WJZ_EASE_OUT_CUBIC;
        anim->from_alpha = 0.9f;
        anim->to_alpha = 1.0f;
        anim->duration_ms = 150;
        break;

    default:
        free(anim);
        return;
    }

    /* 初始化当前值为起始值 */
    anim->cur_x = anim->from_x;
    anim->cur_y = anim->from_y;
    anim->cur_w = anim->from_w;
    anim->cur_h = anim->from_h;
    anim->cur_alpha = anim->from_alpha;

    wl_list_insert(&comp->animations, &anim->link);
    comp->animation_counter++;
}

/* ── 取消指定 surface 的动画 ── */

void wjz_animation_cancel(struct wjz_compositor *comp, struct wjz_surface *surf) {
    struct wjz_animation *anim, *tmp;
    wl_list_for_each_safe(anim, tmp, &comp->animations, link) {
        if (anim->surface == surf) {
            wl_list_remove(&anim->link);
            free(anim);
            comp->animation_counter--;
        }
    }
}

/* ── 更新所有动画（每帧调用） ── */

void wjz_animation_update(struct wjz_compositor *comp, uint32_t now_ms) {
    struct wjz_animation *anim, *tmp;
    bool need_recomposite = false;

    wl_list_for_each_safe(anim, tmp, &comp->animations, link) {
        /* Bug fix: 跳过已失效的动画（surface 被销毁） */
        if (!anim->active || !anim->surface) {
            wl_list_remove(&anim->link);
            free(anim);
            comp->animation_counter--;
            continue;
        }

        uint32_t elapsed = now_ms - anim->start_ms;
        if (anim->duration_ms == 0) {
            /* 瞬时动画（如移动），直接标记完成 */
            anim->active = false;
            continue;
        }

        float t = (float)elapsed / (float)anim->duration_ms;
        if (t >= 1.0f) {
            t = 1.0f;
            anim->active = false;
        }

        /* 应用缓动 */
        float eased = wjz_ease_apply(anim->ease, t);

        /* 插值 */
        anim->cur_x = anim->from_x + (anim->to_x - anim->from_x) * eased;
        anim->cur_y = anim->from_y + (anim->to_y - anim->from_y) * eased;
        anim->cur_w = anim->from_w + (anim->to_w - anim->from_w) * eased;
        anim->cur_h = anim->from_h + (anim->to_h - anim->from_h) * eased;
        anim->cur_alpha = anim->from_alpha + (anim->to_alpha - anim->from_alpha) * eased;

        need_recomposite = true;

        /* 动画完成 */
        if (!anim->active) {
            if (anim->type == WJZ_ANIM_CLOSE) {
                /* 关闭动画完成后取消映射 */
                if (anim->surface) {
                    anim->surface->mapped = false;
                }
            }
            wl_list_remove(&anim->link);
            free(anim);
            comp->animation_counter--;
        }
    }

    /* 如果有动画更新，需要重新合成 */
    if (need_recomposite) {
        /* 触发重新合成 — 在 composite_timer 中会自动处理 */
    }
}

/* ── 查询是否有动画在播放 ── */

bool wjz_animation_is_animating(struct wjz_compositor *comp) {
    if (!comp) return false;
    return !wl_list_empty(&comp->animations);
}

/* ── 获取 surface 的动画状态（渲染时使用） ── */

bool wjz_animation_get_state(struct wjz_compositor *comp, struct wjz_surface *surf,
                              float *x, float *y, float *w, float *h, float *alpha) {
    if (!comp || !surf) return false;
    struct wjz_animation *anim;
    wl_list_for_each(anim, &comp->animations, link) {
        if (anim->surface == surf && anim->active) {
            if (x) *x = anim->cur_x;
            if (y) *y = anim->cur_y;
            if (w) *w = anim->cur_w;
            if (h) *h = anim->cur_h;
            if (alpha) *alpha = anim->cur_alpha;
            return true;
        }
    }
    return false;
}
