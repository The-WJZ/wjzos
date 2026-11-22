/*
 * WJZOS 应用启动动画
 *
 * 从图标位置展开为全屏应用的连贯动画。
 * 600ms 内完成，60fps，每一帧都是自绘。
 *
 * 动画时序 (600ms):
 *   0ms   图标按下，发光扩散
 *   50ms  图标开始放大
 *   150ms 图标"爆开"成粒子流
 *   200ms 粒子流到达目标位置，组成 UI 元素
 *   350ms UI 元素展开 (标题栏/内容区/底栏 依次出现)
 *   500ms 内容淡入
 *   600ms 完成，可以交互
 */
#include "app-launcher.h"
#include <gtk/gtk.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define ANIM_DURATION   600   /* ms */
#define CLOSE_DURATION  400   /* 关闭动画更快 */
#define PARTICLE_COUNT  60
#define FPS             60

/* ── 粒子 ── */
typedef struct {
    float x, y;       /* 当前位置 */
    float tx, ty;     /* 目标位置 */
    float sx, sy;     /* 起始位置 */
    float size;
    float alpha;
    float delay;      /* 延迟启动 (0-1) */
    float speed;      /* 运动速度因子 */
    GdkRGBA color;
} Particle;

/* ── UI 元素飞入动画 ── */
typedef struct {
    float start_x, start_y;   /* 从图标中心出发 */
    float target_x, target_y; /* 目标位置 */
    float current_x, current_y;
    float scale;
    float alpha;
    float delay;              /* 延迟 (0-1) */
    float size_w, size_h;
    GdkRGBA bg_color;
    bool has_content;
    char text[256];
} FlyingElement;

/* ── 阶段 ── */
typedef enum {
    PHASE_IDLE = 0,
    PHASE_PRESS,      /* 0-50ms: 图标按下发光 */
    PHASE_EXPAND,     /* 50-150ms: 图标放大 */
    PHASE_PARTICLES,  /* 150-350ms: 粒子展开 */
    PHASE_ELEMENTS,   /* 350-500ms: UI 元素飞入 */
    PHASE_CONTENT,    /* 500-600ms: 内容淡入 */
    PHASE_DONE,
} LaunchPhase;

/* ── 应用动画配置 ── */
typedef struct {
    const char *app_id;
    GdkRGBA accent;
    int particle_style;  /* 0=散射 1=螺旋 2=波浪 */
    float speed_mult;
} AppAnimConfig;

static const AppAnimConfig anim_configs[] = {
    { .app_id = "org.wjzos.settings",    .accent = {0.494, 0.722, 1.0, 1.0}, .particle_style = 0, .speed_mult = 1.0f },
    { .app_id = "org.wjzos.terminal",    .accent = {0.0, 1.0, 0.5, 1.0},    .particle_style = 1, .speed_mult = 0.8f },
    { .app_id = "org.wjzos.files",       .accent = {1.0, 0.8, 0.3, 1.0},    .particle_style = 0, .speed_mult = 1.0f },
    { .app_id = "org.wjzos.clock",       .accent = {1.0, 0.4, 0.5, 1.0},    .particle_style = 2, .speed_mult = 1.2f },
    { .app_id = "org.wjzos.calc",        .accent = {0.9, 0.5, 1.0, 1.0},    .particle_style = 0, .speed_mult = 0.6f },
    { .app_id = "org.wjzos.code-editor", .accent = {0.3, 0.8, 0.9, 1.0},    .particle_style = 1, .speed_mult = 0.9f },
    { .app_id = "org.wjzos.store",       .accent = {1.0, 0.6, 0.2, 1.0},    .particle_style = 0, .speed_mult = 1.0f },
};

/* ── 主结构 ── */
struct AppLauncher {
    GtkWindow *parent;
    GtkOverlay *overlay;
    GtkDrawingArea *canvas;

    /* 动画状态 */
    LaunchPhase phase;
    guint timer_id;
    int64_t start_time_ms;
    bool is_closing;           /* 是否为关闭动画 */
    int duration;              /* 当前动画时长 */

    /* 图标源信息 */
    int icon_cx, icon_cy;
    int icon_w, icon_h;
    GdkRGBA accent;
    char app_id[128];
    char app_name[128];

    /* 粒子 */
    Particle particles[PARTICLE_COUNT];

    /* 飞入元素 */
    FlyingElement elements[8];
    int element_count;

    /* 结果回调 */
    WjzAppInfo launch_info;
    void (*on_complete)(gpointer);
    gpointer complete_data;
};

/* ── 工具函数 ── */

static int64_t get_time_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static float ease_out_cubic(float t) {
    return 1.0f - powf(1.0f - t, 3.0f);
}

static float ease_out_back(float t) {
    float c1 = 1.70158f;
    float c3 = c1 + 1.0f;
    return 1.0f + c3 * powf(t - 1, 3) + c1 * powf(t - 1, 2);
}

static float ease_out_expo(float t) {
    return t == 1.0f ? 1.0f : 1.0f - powf(2, -10 * t);
}

static float ease_in_out_quint(float t) {
    return t < 0.5f ? 16 * t * t * t * t * t :
           1 - powf(-2 * t + 2, 5) / 2;
}

static float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

static float randf(void) {
    return (float)rand() / RAND_MAX;
}

static GdkRGBA color_lerp(GdkRGBA a, GdkRGBA b, float t) {
    return (GdkRGBA){
        lerp(a.red, b.red, t),
        lerp(a.green, b.green, t),
        lerp(a.blue, b.blue, t),
        lerp(a.alpha, b.alpha, t)
    };
}

/* 查找应用动画配置 */
static const AppAnimConfig *find_anim_config(const char *app_id) {
    if (!app_id) return NULL;
    for (int i = 0; i < (int)G_N_ELEMENTS(anim_configs); i++) {
        if (g_strcmp0(anim_configs[i].app_id, app_id) == 0)
            return &anim_configs[i];
    }
    return NULL;
}

/* ── 初始化粒子 ── */

static void init_particles(AppLauncher *la) {
    int sw = gtk_widget_get_width(GTK_WIDGET(la->canvas));
    int sh = gtk_widget_get_height(GTK_WIDGET(la->canvas));

    /* 目标位置: 散布在屏幕上半部分, 构成应用窗口轮廓 */
    float win_x = sw * 0.05f;
    float win_y = sh * 0.02f;
    float win_w = sw * 0.9f;
    float win_h = sh * 0.85f;

    const AppAnimConfig *cfg = find_anim_config(la->app_id);
    int style = cfg ? cfg->particle_style : 0;

    for (int i = 0; i < PARTICLE_COUNT; i++) {
        Particle *p = &la->particles[i];

        /* 起始: 图标中心 */
        p->sx = la->icon_cx;
        p->sy = la->icon_cy;

        /* 目标: 根据样式分布 */
        if (style == 1) {
            /* 螺旋 */
            float angle = (float)i / PARTICLE_COUNT * G_PI * 6;
            float radius = 50 + randf() * (fminf(win_w, win_h) * 0.4f);
            p->tx = sw / 2 + cosf(angle) * radius;
            p->ty = sh / 2 + sinf(angle) * radius;
        } else if (style == 2) {
            /* 波浪 */
            float progress = (float)i / PARTICLE_COUNT;
            p->tx = win_x + progress * win_w;
            p->ty = win_y + win_h * 0.5f + sinf(progress * G_PI * 4) * win_h * 0.3f;
        } else {
            /* 散射: 沿窗口轮廓分布 */
            int side = rand() % 4;
            switch (side) {
            case 0: /* 顶 */
                p->tx = win_x + randf() * win_w;
                p->ty = win_y + randf() * 30;
                break;
            case 1: /* 右 */
                p->tx = win_x + win_w - randf() * 30;
                p->ty = win_y + randf() * win_h;
                break;
            case 2: /* 底 */
                p->tx = win_x + randf() * win_w;
                p->ty = win_y + win_h - randf() * 30;
                break;
            case 3: /* 左 */
                p->tx = win_x + randf() * 30;
                p->ty = win_y + randf() * win_h;
                break;
            }
        }

        p->x = p->sx;
        p->y = p->sy;
        p->size = 2.0f + randf() * 6.0f;
        p->alpha = 0.0f;
        p->delay = randf() * 0.3f;
        p->speed = 0.5f + randf() * 0.5f;

        /* 基于主题色生成变体 */
        float hue_shift = (randf() - 0.5f) * 0.1f;
        float sat_shift = (randf() - 0.5f) * 0.2f;
        float val_shift = randf() * 0.3f;

        p->color = (GdkRGBA){
            fminf(la->accent.red + hue_shift + val_shift, 1.0f),
            fminf(la->accent.green + sat_shift + val_shift, 1.0f),
            fminf(la->accent.blue + hue_shift, 1.0f),
            1.0f
        };

        /* 30% 白色粒子 (高光) */
        if (randf() < 0.3f) {
            p->color = (GdkRGBA){1, 1, 1, 1};
        }
    }
}

/* ── 初始化飞入元素 ── */

static void init_flying_elements(AppLauncher *la) {
    int sw = gtk_widget_get_width(GTK_WIDGET(la->canvas));
    int sh = gtk_widget_get_height(GTK_WIDGET(la->canvas));

    la->element_count = 5;

    /* 标题栏 */
    FlyingElement *title = &la->elements[0];
    title->start_x = la->icon_cx;
    title->start_y = la->icon_cy;
    title->target_x = sw * 0.05f;
    title->target_y = sh * 0.02f;
    title->size_w = sw * 0.9f;
    title->size_h = 48;
    title->scale = 0.3f;
    title->alpha = 0;
    title->delay = 0.0f;
    title->bg_color = (GdkRGBA){0.1f, 0.1f, 0.13f, 0.98f};
    title->has_content = true;
    strncpy(title->text, la->app_name, sizeof(title->text) - 1);

    /* 主内容区 */
    FlyingElement *content = &la->elements[1];
    content->start_x = la->icon_cx;
    content->start_y = la->icon_cy;
    content->target_x = sw * 0.05f;
    content->target_y = sh * 0.02f + 52;
    content->size_w = sw * 0.9f;
    content->size_h = sh * 0.65f;
    content->scale = 0.1f;
    content->alpha = 0;
    content->delay = 0.15f;
    content->bg_color = (GdkRGBA){0.06f, 0.06f, 0.08f, 1.0f};
    content->has_content = false;

    /* 底栏 */
    FlyingElement *bottom = &la->elements[2];
    bottom->start_x = la->icon_cx;
    bottom->start_y = la->icon_cy;
    bottom->target_x = sw * 0.05f;
    bottom->target_y = sh * 0.02f + 52 + sh * 0.65f + 4;
    bottom->size_w = sw * 0.9f;
    bottom->size_h = 48;
    bottom->scale = 0.2f;
    bottom->alpha = 0;
    bottom->delay = 0.25f;
    bottom->bg_color = (GdkRGBA){0.08f, 0.08f, 0.11f, 0.96f};
    bottom->has_content = false;

    /* 应用图标 (标题栏内) */
    FlyingElement *icon = &la->elements[3];
    icon->start_x = la->icon_cx;
    icon->start_y = la->icon_cy;
    icon->target_x = sw * 0.05f + 12;
    icon->target_y = sh * 0.02f + 8;
    icon->size_w = 32;
    icon->size_h = 32;
    icon->scale = 1.0f;
    icon->alpha = 0;
    icon->delay = 0.05f;
    icon->bg_color = la->accent;
    icon->has_content = false;

    /* 内容占位 */
    FlyingElement *placeholder = &la->elements[4];
    placeholder->start_x = la->icon_cx;
    placeholder->start_y = la->icon_cy;
    placeholder->target_x = sw * 0.5f;
    placeholder->target_y = sh * 0.35f;
    placeholder->size_w = 120;
    placeholder->size_h = 120;
    placeholder->scale = 0.0f;
    placeholder->alpha = 0;
    placeholder->delay = 0.4f;
    placeholder->bg_color = la->accent;
    placeholder->has_content = false;
}

/* ── 绘制函数 ── */

static void draw_background(AppLauncher *la, cairo_t *cr, float t) {
    int w = gtk_widget_get_width(GTK_WIDGET(la->canvas));
    int h = gtk_widget_get_height(GTK_WIDGET(la->canvas));

    /* 暗化背景 */
    float bg_alpha = ease_out_cubic(fminf(t * 2, 1.0f)) * 0.7f;
    cairo_set_source_rgba(cr, 0.02, 0.02, 0.04, bg_alpha);
    cairo_paint(cr);

    /* 图标中心的光环扩散 */
    float glow_radius = ease_out_expo(t) * fmaxf(w, h);
    float glow_alpha = (1.0f - t) * 0.3f;
    if (glow_alpha > 0.01f) {
        cairo_pattern_t *glow = cairo_pattern_create_radial(
            la->icon_cx, la->icon_cy, 0,
            la->icon_cx, la->icon_cy, glow_radius);
        GdkRGBA ac = la->accent;
        cairo_pattern_add_color_stop_rgba(glow, 0,
            ac.red, ac.green, ac.blue, glow_alpha);
        cairo_pattern_add_color_stop_rgba(glow, 0.5,
            ac.red, ac.green, ac.blue, glow_alpha * 0.3f);
        cairo_pattern_add_color_stop_rgba(glow, 1,
            ac.red, ac.green, ac.blue, 0);
        cairo_set_source(cr, glow);
        cairo_paint(cr);
        cairo_pattern_destroy(glow);
    }
}

static void draw_icon_transition(AppLauncher *la, cairo_t *cr, float t) {
    /* 图标: 从原始大小放大, 然后淡出 */
    float scale_t = fminf(t * 3, 1.0f);
    float scale = 1.0f + ease_out_back(scale_t) * 2.0f;
    float alpha = t < 0.3f ? 1.0f : 1.0f - (t - 0.3f) / 0.2f;
    if (alpha < 0) alpha = 0;
    if (alpha < 0.01f) return;

    float iw = la->icon_w * scale;
    float ih = la->icon_h * scale;
    float ix = la->icon_cx - iw / 2;
    float iy = la->icon_cy - ih / 2;

    cairo_save(cr);
    cairo_translate(cr, la->icon_cx, la->icon_cy);
    cairo_scale(cr, scale, scale);
    cairo_translate(cr, -la->icon_cx, -la->icon_cy);

    /* 图标背景圆角矩形 */
    cairo_set_source_rgba(cr,
        la->accent.red, la->accent.green, la->accent.blue, alpha * 0.3f);
    double rr = fmin(iw, ih) * 0.22;
    cairo_new_path(cr);
    cairo_arc(cr, ix + iw - rr, iy + rr, rr, -G_PI / 2, 0);
    cairo_arc(cr, ix + iw - rr, iy + ih - rr, rr, 0, G_PI / 2);
    cairo_arc(cr, ix + rr, iy + ih - rr, rr, G_PI / 2, G_PI);
    cairo_arc(cr, ix + rr, iy + rr, rr, G_PI, 3 * G_PI / 2);
    cairo_close_path(cr);
    cairo_fill(cr);

    /* 应用名称 */
    if (la->app_name[0] && alpha > 0.5f) {
        cairo_select_font_face(cr, "Noto Sans CJK SC",
            CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 18);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, la->app_name, &ext);
        cairo_set_source_rgba(cr, 1, 1, 1, alpha);
        cairo_move_to(cr, la->icon_cx - ext.width / 2,
            la->icon_cy + la->icon_h * scale / 2 + ext.height + 16);
        cairo_show_text(cr, la->app_name);
    }

    cairo_restore(cr);
}

static void draw_particles(AppLauncher *la, cairo_t *cr, float phase_t) {
    for (int i = 0; i < PARTICLE_COUNT; i++) {
        Particle *p = &la->particles[i];
        float pt = (phase_t - p->delay) / (1.0f - p->delay);
        if (pt < 0) pt = 0;
        if (pt > 1) pt = 1;

        float ep = ease_out_cubic(pt) * p->speed;

        if (la->is_closing) {
            /* 关闭动画: 从当前位置收回图标 */
            p->x = p->tx + (p->sx - p->tx) * ep;
            p->y = p->ty + (p->sy - p->ty) * ep;
        } else {
            p->x = p->sx + (p->tx - p->sx) * ep;
            p->y = p->sy + (p->ty - p->sy) * ep;
        }

        /* 大小: 从小到大再到小 */
        float size_t = pt < 0.3f ? pt / 0.3f : 1.0f - (pt - 0.3f) / 0.7f;
        float size = p->size * size_t;

        /* 透明度 */
        float alpha = pt < 0.1f ? pt / 0.1f :
                      pt > 0.7f ? (1.0f - pt) / 0.3f : 1.0f;

        if (alpha < 0.01f || size < 0.5f) continue;

        /* 拖尾效果 */
        if (pt > 0.05f && pt < 0.8f) {
            float trail_len = size * 3;
            float dx = la->is_closing ? (p->sx - p->tx) : (p->tx - p->sx);
            float dy = la->is_closing ? (p->sy - p->ty) : (p->ty - p->sy);
            float dist = sqrtf(dx * dx + dy * dy);
            if (dist > 1) {
                float nx = dx / dist;
                float ny = dy / dist;
                cairo_pattern_t *trail = cairo_pattern_create_linear(
                    p->x, p->y,
                    p->x - nx * trail_len, p->y - ny * trail_len);
                cairo_pattern_add_color_stop_rgba(trail, 0,
                    p->color.red, p->color.green, p->color.blue,
                    alpha * 0.6f);
                cairo_pattern_add_color_stop_rgba(trail, 1,
                    p->color.red, p->color.green, p->color.blue, 0);
                cairo_set_source(cr, trail);
                cairo_set_line_width(cr, size * 0.6f);
                cairo_move_to(cr, p->x, p->y);
                cairo_line_to(cr,
                    p->x - nx * trail_len, p->y - ny * trail_len);
                cairo_stroke(cr);
                cairo_pattern_destroy(trail);
            }
        }

        /* 粒子本身 */
        cairo_set_source_rgba(cr,
            p->color.red, p->color.green, p->color.blue, alpha);
        cairo_arc(cr, p->x, p->y, size, 0, 2 * G_PI);
        cairo_fill(cr);
    }
}

static void draw_flying_elements(AppLauncher *la, cairo_t *cr, float phase_t) {
    for (int i = 0; i < la->element_count; i++) {
        FlyingElement *e = &la->elements[i];
        float et = (phase_t - e->delay) / (1.0f - e->delay);
        if (et < 0) et = 0;
        if (et > 1) et = 1;

        float ep = ease_out_cubic(et);

        if (la->is_closing) {
            /* 关闭: 从当前位置缩回图标 */
            e->current_x = lerp(e->current_x, la->icon_cx, ep);
            e->current_y = lerp(e->current_y, la->icon_cy, ep);
            e->scale = lerp(e->scale, 0.1f, ease_out_cubic(et));
            e->alpha = 1.0f - ease_out_expo(et);
        } else {
            e->current_x = lerp(e->start_x, e->target_x, ep);
            e->current_y = lerp(e->start_y, e->target_y, ep);
            e->scale = lerp(0.1f, 1.0f, ease_out_back(et));
            e->alpha = ease_out_expo(et);
        }

        if (e->alpha < 0.01f) continue;

        float w = e->size_w * e->scale;
        float h = e->size_h * e->scale;
        float x = e->current_x - w / 2;
        float y = e->current_y - h / 2;

        /* 元素背景 */
        cairo_save(cr);
        cairo_translate(cr, e->current_x, e->current_y);
        cairo_scale(cr, e->scale, e->scale);
        cairo_translate(cr, -e->current_x, -e->current_y);

        cairo_set_source_rgba(cr,
            e->bg_color.red, e->bg_color.green, e->bg_color.blue,
            e->bg_color.alpha * e->alpha);

        double rr = fmin(w, h) * 0.1;
        cairo_new_path(cr);
        cairo_arc(cr, x + w - rr, y + rr, rr, -G_PI / 2, 0);
        cairo_arc(cr, x + w - rr, y + h - rr, rr, 0, G_PI / 2);
        cairo_arc(cr, x + rr, y + h - rr, rr, G_PI / 2, G_PI);
        cairo_arc(cr, x + rr, y + rr, rr, G_PI, 3 * G_PI / 2);
        cairo_close_path(cr);
        cairo_fill(cr);

        /* 元素文字 */
        if (e->has_content && e->text[0]) {
            cairo_select_font_face(cr, "Noto Sans CJK SC",
                CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 14);
            cairo_set_source_rgba(cr, 1, 1, 1, e->alpha * 0.9f);
            cairo_move_to(cr, x + 52, y + 30);
            cairo_show_text(cr, e->text);
        }

        cairo_restore(cr);
    }
}

static void draw_content_fade(AppLauncher *la, cairo_t *cr, float t) {
    int sw = gtk_widget_get_width(GTK_WIDGET(la->canvas));
    int sh = gtk_widget_get_height(GTK_WIDGET(la->canvas));

    float win_x = sw * 0.05f;
    float win_y = sh * 0.02f + 52;
    float win_w = sw * 0.9f;
    float win_h = sh * 0.65f;

    /* 加载动画: 三个点脉冲 */
    float dot_size = 4.0f;
    float dot_spacing = 20.0f;
    float center_x = win_x + win_w / 2;
    float center_y = win_y + win_h / 2;

    for (int i = 0; i < 3; i++) {
        float dt = fmodf(t * 3 + i * 0.33f, 1.0f);
        float pulse = sinf(dt * G_PI);
        float dx = center_x + (i - 1) * dot_spacing;

        cairo_set_source_rgba(cr,
            la->accent.red, la->accent.green, la->accent.blue,
            0.5f + pulse * 0.5f);
        cairo_arc(cr, dx, center_y, dot_size + pulse * 2, 0, 2 * G_PI);
        cairo_fill(cr);
    }
}

/* ── 主绘制回调 ── */

static void on_canvas_draw(GtkDrawingArea *area, cairo_t *cr,
                           int width, int height, gpointer data) {
    (void)area;
    (void)width;
    (void)height;
    AppLauncher *la = data;

    if (la->phase == PHASE_IDLE) return;

    float elapsed = (float)(get_time_ms() - la->start_time_ms);
    float total_t = fminf(elapsed / la->duration, 1.0f);

    /* 阶段时间范围 (基于总时长的比例) */
    float dur = la->duration;
    float press_t    = fminf(elapsed / (dur * 0.083f), 1.0f);
    float expand_t   = elapsed < dur * 0.083f ? 0 : fminf((elapsed - dur * 0.083f) / (dur * 0.167f), 1.0f);
    float particle_t = elapsed < dur * 0.25f  ? 0 : fminf((elapsed - dur * 0.25f)  / (dur * 0.333f), 1.0f);
    float element_t  = elapsed < dur * 0.583f ? 0 : fminf((elapsed - dur * 0.583f) / (dur * 0.25f),  1.0f);
    float content_t  = elapsed < dur * 0.833f ? 0 : fminf((elapsed - dur * 0.833f) / (dur * 0.167f), 1.0f);

    /* 1. 背景 + 光环 */
    draw_background(la, cr, total_t);

    /* 2. 图标过渡 (前半段) */
    if (total_t < 0.5f) {
        draw_icon_transition(la, cr, la->is_closing ? (0.5f - total_t) * 2 : total_t * 2);
    }

    /* 3. 粒子展开 */
    if (particle_t > 0 && particle_t < 1.05f) {
        draw_particles(la, cr, particle_t);
    }

    /* 4. UI 元素飞入 */
    if (element_t > 0) {
        draw_flying_elements(la, cr, element_t);
    }

    /* 5. 内容淡入 */
    if (content_t > 0 && la->phase != PHASE_DONE) {
        draw_content_fade(la, cr, content_t);
    }
}

/* ── 动画定时器 ── */

static gboolean on_animation_tick(gpointer data) {
    AppLauncher *la = data;
    int64_t elapsed = get_time_ms() - la->start_time_ms;
    int dur = la->duration;

    /* 更新阶段 */
    if (elapsed < dur * 0.083f)       la->phase = PHASE_PRESS;
    else if (elapsed < dur * 0.25f)   la->phase = PHASE_EXPAND;
    else if (elapsed < dur * 0.583f)  la->phase = PHASE_PARTICLES;
    else if (elapsed < dur * 0.833f)  la->phase = PHASE_ELEMENTS;
    else if (elapsed < dur)           la->phase = PHASE_CONTENT;
    else {
        la->phase = PHASE_DONE;
        /* 隐藏动画画布 */
        gtk_widget_set_visible(GTK_WIDGET(la->canvas), FALSE);
        la->timer_id = 0;

        if (la->on_complete) {
            la->on_complete(la->complete_data);
            la->on_complete = NULL;
        }
        return G_SOURCE_REMOVE;
    }

    gtk_widget_queue_draw(GTK_WIDGET(la->canvas));
    return G_SOURCE_CONTINUE;
}

/* ── 公开 API ── */

AppLauncher *app_launcher_new(GtkWindow *parent, GtkOverlay *overlay) {
    AppLauncher *la = calloc(1, sizeof(AppLauncher));
    la->parent = parent;
    la->overlay = overlay;
    la->phase = PHASE_IDLE;

    /* 创建全屏覆盖画布 */
    la->canvas = GTK_DRAWING_AREA(gtk_drawing_area_new());
    gtk_widget_set_hexpand(GTK_WIDGET(la->canvas), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(la->canvas), TRUE);
    gtk_drawing_area_set_draw_func(la->canvas, on_canvas_draw, la, NULL);

    /* 放在 overlay 最上层 */
    gtk_overlay_add_overlay(overlay, GTK_WIDGET(la->canvas));
    gtk_widget_set_visible(GTK_WIDGET(la->canvas), FALSE);

    return la;
}

GtkWidget *app_launcher_get_widget(AppLauncher *la) {
    return GTK_WIDGET(la->canvas);
}

void app_launcher_launch(AppLauncher *la,
                         const WjzAppInfo *info,
                         int icon_x, int icon_y,
                         int icon_w, int icon_h) {
    if (la->timer_id) return; /* 动画中 */

    la->is_closing = false;
    la->duration = ANIM_DURATION;

    /* 保存源信息 */
    strncpy(la->app_id, info->name ? info->name : "", sizeof(la->app_id) - 1);
    strncpy(la->app_name, info->display_name ? info->display_name :
            (info->name ? info->name : ""), sizeof(la->app_name) - 1);

    la->icon_cx = icon_x + icon_w / 2;
    la->icon_cy = icon_y + icon_h / 2;
    la->icon_w = icon_w;
    la->icon_h = icon_h;

    /* 查找应用专属主题色 */
    const AppAnimConfig *cfg = find_anim_config(info->name);
    la->accent = cfg ? cfg->accent : (GdkRGBA){0.494, 0.722, 1.0, 1.0};

    /* 保存启动信息 */
    la->launch_info = *info;

    /* 初始化动画数据 */
    srand(get_time_ms());
    init_particles(la);
    init_flying_elements(la);

    /* 显示画布，启动动画 */
    gtk_widget_set_visible(GTK_WIDGET(la->canvas), TRUE);
    la->phase = PHASE_PRESS;
    la->start_time_ms = get_time_ms();

    /* 60fps 动画循环 */
    la->timer_id = g_timeout_add(1000 / FPS, on_animation_tick, la);
}

void app_launcher_close_animation(AppLauncher *launcher,
                                  int icon_x, int icon_y,
                                  int icon_w, int icon_h) {
    AppLauncher *la = launcher;
    if (la->timer_id) return;

    la->is_closing = true;
    la->duration = CLOSE_DURATION;

    la->icon_cx = icon_x + icon_w / 2;
    la->icon_cy = icon_y + icon_h / 2;

    /* 粒子反向: 从边缘收回图标 */
    for (int i = 0; i < PARTICLE_COUNT; i++) {
        Particle *p = &la->particles[i];
        float tmp_x = p->sx;
        float tmp_y = p->sy;
        p->sx = p->x;
        p->sy = p->y;
        p->tx = tmp_x;
        p->ty = tmp_y;
    }

    /* 元素反向: 从当前位置缩回图标中心 */
    for (int i = 0; i < la->element_count; i++) {
        FlyingElement *e = &la->elements[i];
        e->start_x = e->current_x;
        e->start_y = e->current_y;
        e->target_x = la->icon_cx;
        e->target_y = la->icon_cy;
        e->delay = (la->element_count - i) * 0.05f; /* 反序 */
    }

    gtk_widget_set_visible(GTK_WIDGET(la->canvas), TRUE);
    la->phase = PHASE_ELEMENTS;
    la->start_time_ms = get_time_ms();
    la->timer_id = g_timeout_add(1000 / FPS, on_animation_tick, la);
}

bool app_launcher_is_animating(AppLauncher *la) {
    return la->timer_id != 0;
}

void app_launcher_set_on_complete(AppLauncher *la,
                                  void (*callback)(gpointer),
                                  gpointer data) {
    la->on_complete = callback;
    la->complete_data = data;
}
