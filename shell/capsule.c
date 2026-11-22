/*
 * capsule.c — WJZOS Dynamic Island 胶囊 (改造版)
 *
 * 改造点:
 * - /sys/class/power_supply/BAT0 → wjz_hal_battery_*()
 * - D-Bus MPRIS → wjz_ipc_signal_*()
 * - D-Bus 通知 → wjz_ipc_signal_*()
 * - 时钟 clock_gettime → wjzposix (兼容)
 */

#include "capsule.h"
#include "gtk-compat.h"
#include "wjzhal.h"
#include "wjzipc.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

/* ═══════════════════════════════════════════════════════════════
 *  内部状态
 * ═══════════════════════════════════════════════════════════════ */

typedef enum {
    CAPSULE_MODE_NONE,
    CAPSULE_MODE_MUSIC,
    CAPSULE_MODE_NOTIFICATION,
    CAPSULE_MODE_CHARGING,
    CAPSULE_MODE_CALL,
    CAPSULE_MODE_AI,
    CAPSULE_MODE_TIMER,
    CAPSULE_MODE_RECORDING,
    CAPSULE_MODE_HOTSPOT,
} CapsuleMode;

typedef enum {
    RIGHT_MODE_NONE,
    RIGHT_MODE_TIMER,
    RIGHT_MODE_RECORDING,
    RIGHT_MODE_HOTSPOT,
} RightMode;

struct _WjzCapsule {
    GtkWidget parent;

    /* 左侧胶囊 */
    CapsuleMode left_mode;
    char music_title[128];
    char music_artist[64];
    float music_progress;     /* 0.0-1.0 */
    bool music_playing;

    char notif_app[64];
    char notif_title[128];
    char notif_body[256];
    guint notif_timeout_id;

    int charge_pct;
    bool charging;

    char call_name[128];
    bool call_active;

    char ai_action[64];
    float ai_progress;

    /* 右侧胶囊 */
    RightMode right_mode;
    int timer_seconds;
    guint timer_tick_id;
    int recording_seconds;
    int hotspot_clients;

    /* 摄像头孔 */
    int camera_hole_x;

    /* 动画 */
    float expand_left;   /* 0.0-1.0 */
    float expand_right;  /* 0.0-1.0 */
    guint anim_tick_id;
};

G_DEFINE_TYPE(WjzCapsule, wjz_capsule, GTK_TYPE_WIDGET)

/* ═══════════════════════════════════════════════════════════════
 *  充电状态 — 原: fopen("/sys/class/power_supply/BAT0/...")
 *  改: wjz_hal_battery_*()
 * ═══════════════════════════════════════════════════════════════ */

static void update_charging(WjzCapsule *self) {
    int pct = wjz_hal_battery_pct();
    bool ch = wjz_hal_battery_charging();

    if (pct != self->charge_pct || ch != self->charging) {
        self->charge_pct = pct;
        self->charging = ch;

        if (ch && self->left_mode == CAPSULE_MODE_NONE) {
            self->left_mode = CAPSULE_MODE_CHARGING;
        } else if (!ch && self->left_mode == CAPSULE_MODE_CHARGING) {
            self->left_mode = CAPSULE_MODE_NONE;
        }

        gtk_widget_queue_draw(GTK_WIDGET(self));
    }
}

static gboolean charging_tick(gpointer data) {
    WjzCapsule *self = data;
    update_charging(self);
    return G_SOURCE_CONTINUE;
}

/* ═══════════════════════════════════════════════════════════════
 *  媒体播放 — 原: GDBus + MPRIS
 *  改: wjz_ipc_signal_connect(WJZ_SVC_MEDIA, ...)
 * ═══════════════════════════════════════════════════════════════ */

static void on_media_signal(const wjz_ipc_msg_t *msg, void *userdata) {
    WjzCapsule *self = userdata;

    /* 解析媒体信号 payload */
    /* 格式: [title_string, artist_string, progress_float, playing_int32] */
    const char *title = wjz_ipc_msg_get_string(msg, 0);
    const char *artist = wjz_ipc_msg_get_string(msg, 1);
    int playing = wjz_ipc_msg_get_int32(msg, 3);

    if (title) strncpy(self->music_title, title, sizeof(self->music_title) - 1);
    if (artist) strncpy(self->music_artist, artist, sizeof(self->music_artist) - 1);
    self->music_playing = playing;

    if (self->music_playing) {
        self->left_mode = CAPSULE_MODE_MUSIC;
    } else if (self->left_mode == CAPSULE_MODE_MUSIC) {
        self->left_mode = CAPSULE_MODE_NONE;
    }

    gtk_widget_queue_draw(GTK_WIDGET(self));
}

/* ═══════════════════════════════════════════════════════════════
 *  通知 — 原: D-Bus 信号
 *  改: wjz_ipc_signal_connect(WJZ_SVC_NOTIFICATION, ...)
 * ═══════════════════════════════════════════════════════════════ */

static void hide_notification(WjzCapsule *self) {
    self->notif_timeout_id = 0;
    if (self->left_mode == CAPSULE_MODE_NOTIFICATION) {
        self->left_mode = CAPSULE_MODE_NONE;
        gtk_widget_queue_draw(GTK_WIDGET(self));
    }
}

static void on_notification_signal(const wjz_ipc_msg_t *msg, void *userdata) {
    WjzCapsule *self = userdata;

    const char *app = wjz_ipc_msg_get_string(msg, 0);
    const char *title = wjz_ipc_msg_get_string(msg, 1);
    const char *body = wjz_ipc_msg_get_string(msg, 2);

    if (app) strncpy(self->notif_app, app, sizeof(self->notif_app) - 1);
    if (title) strncpy(self->notif_title, title, sizeof(self->notif_title) - 1);
    if (body) strncpy(self->notif_body, body, sizeof(self->notif_body) - 1);

    self->left_mode = CAPSULE_MODE_NOTIFICATION;
    gtk_widget_queue_draw(GTK_WIDGET(self));

    /* 4 秒后自动消失 */
    if (self->notif_timeout_id) g_source_remove(self->notif_timeout_id);
    self->notif_timeout_id = g_timeout_add(4000, (GSourceFunc)hide_notification, self);
}

/* ═══════════════════════════════════════════════════════════════
 *  来电 — 原: D-Bus 信号
 *  改: wjz_ipc_signal_connect(WJZ_SVC_PHONE, ...)
 * ═══════════════════════════════════════════════════════════════ */

static void on_call_signal(const wjz_ipc_msg_t *msg, void *userdata) {
    WjzCapsule *self = userdata;

    int active = wjz_ipc_msg_get_int32(msg, 0);
    const char *name = wjz_ipc_msg_get_string(msg, 1);

    if (name) strncpy(self->call_name, name, sizeof(self->call_name) - 1);
    self->call_active = active;

    if (active) {
        self->left_mode = CAPSULE_MODE_CALL;
    } else if (self->left_mode == CAPSULE_MODE_CALL) {
        self->left_mode = CAPSULE_MODE_NONE;
    }

    gtk_widget_queue_draw(GTK_WIDGET(self));
}

/* ═══════════════════════════════════════════════════════════════
 *  初始化
 * ═══════════════════════════════════════════════════════════════ */

static void wjz_capsule_init(WjzCapsule *self) {
    self->left_mode = CAPSULE_MODE_NONE;
    self->right_mode = RIGHT_MODE_NONE;
    self->charge_pct = -1;

    /* 充电监控 — 每 30 秒检查 */
    update_charging(self);
    g_timeout_add_seconds(30, charging_tick, self);

    /* IPC 信号订阅 (替代 D-Bus) */
    wjz_ipc_signal_connect(WJZ_SVC_MEDIA, 0 /* STATE_CHANGED */,
                           on_media_signal, self);
    wjz_ipc_signal_connect(WJZ_SVC_NOTIFICATION, 0 /* NOTIFICATION */,
                           on_notification_signal, self);
    wjz_ipc_signal_connect(WJZ_SVC_PHONE, 0 /* CALL_STATE */,
                           on_call_signal, self);
}

/* ═══════════════════════════════════════════════════════════════
 *  绘制
 * ═══════════════════════════════════════════════════════════════ */

static void draw_left_capsule(WjzCapsule *self, cairo_t *cr, int x, int y, int w, int h) {
    if (self->left_mode == CAPSULE_MODE_NONE) return;

    /* 背景 */
    cairo_rounded_rectangle(cr, x, y, w, h, h / 2.0);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.85);
    cairo_fill(cr);

    /* 内容 */
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_set_font_size(cr, 12);

    switch (self->left_mode) {
    case CAPSULE_MODE_MUSIC:
        cairo_move_to(cr, x + 10, y + 16);
        cairo_show_text(cr, self->music_playing ? "▶" : "⏸");
        cairo_move_to(cr, x + 28, y + 12);
        cairo_show_text(cr, self->music_title);
        cairo_move_to(cr, x + 28, y + 24);
        cairo_set_font_size(cr, 10);
        cairo_show_text(cr, self->music_artist);
        /* 进度条 */
        cairo_set_source_rgba(cr, 1, 1, 1, 0.3);
        cairo_rectangle(cr, x + 10, y + h - 4, w - 20, 2);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_rectangle(cr, x + 10, y + h - 4, (w - 20) * self->music_progress, 2);
        cairo_fill(cr);
        break;

    case CAPSULE_MODE_NOTIFICATION:
        cairo_move_to(cr, x + 10, y + 16);
        cairo_show_text(cr, self->notif_app);
        cairo_move_to(cr, x + 10, y + 30);
        cairo_show_text(cr, self->notif_title);
        break;

    case CAPSULE_MODE_CHARGING:
        cairo_move_to(cr, x + 10, y + 20);
        char buf[32];
        snprintf(buf, sizeof(buf), "🔋 %d%%", self->charge_pct);
        cairo_show_text(cr, buf);
        break;

    case CAPSULE_MODE_CALL:
        cairo_move_to(cr, x + 10, y + 20);
        cairo_show_text(cr, self->call_active ? "📞 通话中" : "📞 来电");
        cairo_move_to(cr, x + 10, y + 34);
        cairo_show_text(cr, self->call_name);
        break;

    case CAPSULE_MODE_AI:
        cairo_move_to(cr, x + 10, y + 20);
        cairo_show_text(cr, self->ai_action);
        break;

    default:
        break;
    }
}

static void draw_right_capsule(WjzCapsule *self, cairo_t *cr, int x, int y, int w, int h) {
    if (self->right_mode == RIGHT_MODE_NONE) return;

    cairo_rounded_rectangle(cr, x, y, w, h, h / 2.0);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.85);
    cairo_fill(cr);

    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_set_font_size(cr, 12);

    switch (self->right_mode) {
    case RIGHT_MODE_TIMER: {
        char buf[32];
        int m = self->timer_seconds / 60;
        int s = self->timer_seconds % 60;
        snprintf(buf, sizeof(buf), "⏱ %02d:%02d", m, s);
        cairo_move_to(cr, x + 10, y + 20);
        cairo_show_text(cr, buf);
        break;
    }
    case RIGHT_MODE_RECORDING: {
        char buf[32];
        snprintf(buf, sizeof(buf), "📹 %02d:%02d",
                 self->recording_seconds / 60, self->recording_seconds % 60);
        cairo_move_to(cr, x + 10, y + 20);
        cairo_show_text(cr, buf);
        break;
    }
    case RIGHT_MODE_HOTSPOT: {
        char buf[32];
        snprintf(buf, sizeof(buf), "📡 %d 设备", self->hotspot_clients);
        cairo_move_to(cr, x + 10, y + 20);
        cairo_show_text(cr, buf);
        break;
    }
    default:
        break;
    }
}

static void draw_camera_hole(WjzCapsule *self, cairo_t *cr, int cx, int cy) {
    cairo_arc(cr, cx, cy, 6, 0, 2 * G_PI);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.9);
    cairo_fill(cr);
}

static void wjz_capsule_snapshot(GtkWidget *widget, GtkSnapshot *snapshot) {
    WjzCapsule *self = WJZ_CAPSULE(widget);
    int width = gtk_widget_get_width(widget);
    int height = gtk_widget_get_height(widget);

    cairo_t *cr = gtk_snapshot_append_cairo(snapshot,
        &GRAPHENE_RECT_INIT(0, 0, width, height));

    int capsule_h = 36;
    int capsule_y = (height - capsule_h) / 2;
    int hole_x = width / 2;

    /* 左侧胶囊 */
    int left_w = (self->left_mode != CAPSULE_MODE_NONE) ? 180 : 0;
    if (left_w > 0) {
        draw_left_capsule(self, cr, hole_x - left_w - 12, capsule_y, left_w, capsule_h);
    }

    /* 右侧胶囊 */
    int right_w = (self->right_mode != RIGHT_MODE_NONE) ? 100 : 0;
    if (right_w > 0) {
        draw_right_capsule(self, cr, hole_x + 12, capsule_y, right_w, capsule_h);
    }

    /* 摄像头孔 */
    draw_camera_hole(self, cr, hole_x, height / 2);

    cairo_destroy(cr);
}

static void wjz_capsule_class_init(WjzCapsuleClass *klass) {
    GtkWidgetClass *wc = GTK_WIDGET_CLASS(klass);
    wc->snapshot = wjz_capsule_snapshot;
}

WjzCapsule *wjz_capsule_new(void) {
    return g_object_new(WJZ_TYPE_CAPSULE, NULL);
}

/* ── 公共 API 实现 ── */

void wjz_capsule_push_notification(WjzCapsule *s, const char *app_name,
    const char *app_icon, const char *title, const char *body) {
    if (app_name) strncpy(s->notif_app, app_name, sizeof(s->notif_app) - 1);
    if (title) strncpy(s->notif_title, title, sizeof(s->notif_title) - 1);
    if (body) strncpy(s->notif_body, body, sizeof(s->notif_body) - 1);
    s->left_mode = CAPSULE_MODE_NOTIFICATION;
    gtk_widget_queue_draw(GTK_WIDGET(s));
    if (s->notif_timeout_id) g_source_remove(s->notif_timeout_id);
    s->notif_timeout_id = g_timeout_add(4000, (GSourceFunc)hide_notification, s);
}

void wjz_capsule_set_music(WjzCapsule *s, const WjzCapsuleMusicInfo *info) {
    if (!info) return;
    if (info->title) strncpy(s->music_title, info->title, sizeof(s->music_title) - 1);
    if (info->artist) strncpy(s->music_artist, info->artist, sizeof(s->music_artist) - 1);
    s->music_playing = info->playing;
    s->left_mode = CAPSULE_MODE_MUSIC;
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_clear_music(WjzCapsule *s) {
    if (s->left_mode == CAPSULE_MODE_MUSIC) {
        s->left_mode = CAPSULE_MODE_NONE;
        gtk_widget_queue_draw(GTK_WIDGET(s));
    }
}

void wjz_capsule_set_timer(WjzCapsule *s, int remaining_seconds, const char *label) {
    s->timer_seconds = remaining_seconds;
    s->right_mode = RIGHT_MODE_TIMER;
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_clear_timer(WjzCapsule *s) {
    if (s->right_mode == RIGHT_MODE_TIMER) {
        s->right_mode = RIGHT_MODE_NONE;
        gtk_widget_queue_draw(GTK_WIDGET(s));
    }
}

void wjz_capsule_set_call(WjzCapsule *s, const char *caller, const char *avatar, gboolean incoming) {
    if (caller) strncpy(s->call_name, caller, sizeof(s->call_name) - 1);
    s->call_active = incoming;
    s->left_mode = CAPSULE_MODE_CALL;
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_clear_call(WjzCapsule *s) {
    if (s->left_mode == CAPSULE_MODE_CALL) {
        s->left_mode = CAPSULE_MODE_NONE;
        gtk_widget_queue_draw(GTK_WIDGET(s));
    }
}

void wjz_capsule_set_charging(WjzCapsule *s, int pct, gboolean charging) {
    s->charge_pct = pct;
    s->charging = charging;
    if (charging) s->left_mode = CAPSULE_MODE_CHARGING;
    else if (s->left_mode == CAPSULE_MODE_CHARGING) s->left_mode = CAPSULE_MODE_NONE;
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_set_recording(WjzCapsule *s, int elapsed) {
    s->recording_seconds = elapsed;
    s->right_mode = RIGHT_MODE_RECORDING;
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_clear_recording(WjzCapsule *s) {
    if (s->right_mode == RIGHT_MODE_RECORDING) {
        s->right_mode = RIGHT_MODE_NONE;
        gtk_widget_queue_draw(GTK_WIDGET(s));
    }
}

void wjz_capsule_set_hotspot(WjzCapsule *s, int connected) {
    s->hotspot_clients = connected;
    s->right_mode = RIGHT_MODE_HOTSPOT;
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_clear_hotspot(WjzCapsule *s) {
    if (s->right_mode == RIGHT_MODE_HOTSPOT) {
        s->right_mode = RIGHT_MODE_NONE;
        gtk_widget_queue_draw(GTK_WIDGET(s));
    }
}

void wjz_capsule_set_exercise(WjzCapsule *s, const WjzCapsuleExercise *info) {
    s->left_mode = CAPSULE_MODE_AI;
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_clear_exercise(WjzCapsule *s) {
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_set_ai_progress(WjzCapsule *s, const char *title,
                                   const char *detail, int progress_pct) {
    if (title) strncpy(s->ai_action, title, sizeof(s->ai_action) - 1);
    s->ai_progress = progress_pct / 100.0f;
    s->left_mode = CAPSULE_MODE_AI;
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_clear_ai_progress(WjzCapsule *s) {
    if (s->left_mode == CAPSULE_MODE_AI) {
        s->left_mode = CAPSULE_MODE_NONE;
        gtk_widget_queue_draw(GTK_WIDGET(s));
    }
}

void wjz_capsule_expand(WjzCapsule *s) {
    s->expand_left = 1.0f;
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_collapse(WjzCapsule *s) {
    s->left_mode = CAPSULE_MODE_NONE;
    s->right_mode = RIGHT_MODE_NONE;
    s->expand_left = 0.0f;
    s->expand_right = 0.0f;
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_capsule_dismiss(WjzCapsule *s) {
    wjz_capsule_collapse(s);
}

void wjz_capsule_dismiss_all(WjzCapsule *s) {
    wjz_capsule_collapse(s);
}

gboolean wjz_capsule_is_expanded(WjzCapsule *s) {
    return s->expand_left > 0.0f || s->expand_right > 0.0f;
}

void wjz_island_set(WjzCapsule *s, WjzIslandPos pos, WjzIslandMode mode) {
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_island_clear(WjzCapsule *s, WjzIslandPos pos) {
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_island_expand(WjzCapsule *s, WjzIslandPos pos) {
    gtk_widget_queue_draw(GTK_WIDGET(s));
}

void wjz_island_collapse(WjzCapsule *s, WjzIslandPos pos) {
    gtk_widget_queue_draw(GTK_WIDGET(s));
}
