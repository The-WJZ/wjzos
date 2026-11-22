#define _GNU_SOURCE
#include <gtk/gtk.h>
#include <adwaita.h>
#include <json-glib/json-glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* GTK 4.12 compat: load_from_string → load_from_data */
#if !GTK_CHECK_VERSION(4,12,0)
#define gtk_css_provider_load_from_string(css, str) \
    gtk_css_provider_load_from_data(css, str, -1)
#endif

#include "panel.h"
#include "launcher.h"
#include "nav-bar.h"
#include "quick-settings.h"
#include "notification.h"
#include "notification-center.h"
#include "lock-screen.h"
#include "app-manager.h"
#include "tray.h"
#include "capsule.h"
#include "mpris-monitor.h"
#include "charging-monitor.h"
#include "recording-monitor.h"
#include "dialog.h"
#include "screen-settings.h"
#include "app-launcher.h"
#include "search-overlay.h"

static char *read_setting(const char *key, const char *def) {
    gchar *c = NULL; gsize l;
    if (!g_file_get_contents("/opt/wjzos/config/settings.json", &c, &l, NULL)) return g_strdup(def);
    GError *err = NULL; JsonParser *p = json_parser_new();
    if (!json_parser_load_from_data(p, c, l, &err)) { g_clear_error(&err); g_free(c); g_object_unref(p); return g_strdup(def); }
    JsonObject *root = json_node_get_object(json_parser_get_root(p));
    char *r = g_strdup(def);
    if (json_object_has_member(root, key)) {
        JsonNode *n = json_object_get_member(root, key);
        if (n && JSON_NODE_HOLDS_VALUE(n)) {
            g_free(r);
            if (json_node_get_value_type(n) == G_TYPE_STRING) r = g_strdup(json_object_get_string_member(root, key));
            else if (json_node_get_value_type(n) == G_TYPE_BOOLEAN) r = g_strdup(json_object_get_boolean_member(root, key) ? "true" : "false");
            else r = g_strdup_printf("%" G_GINT64_FORMAT, json_object_get_int_member(root, key));
        }
    }
    g_free(c); g_object_unref(p); return r;
}

typedef struct {
    AdwApplication *app; GtkWindow *window; GtkOverlay *overlay;
    WjzPanel *panel; WjzLauncher *launcher; WjzNavBar *nav_bar;
    WjzQuickSettings *qs; GtkRevealer *qs_revealer;
    WjzNotificationCenter *nc; GtkRevealer *nc_revealer;
    WjzCapsule *capsule; WjzMprisMonitor *mpris;
    WjzChargingMonitor *charger; WjzRecordingMonitor *recorder;
    WjzLockScreen *lock; WjzNotifyDaemon *notify; WjzAppManager *app_mgr;
    WjzDialog *dialog; WjzScreenSettings *screen_settings;
    WjzSearchOverlay *search_overlay;
    GtkWidget *backdrop; GFileMonitor *settings_mon; gboolean launcher_vis;
    AppLauncher *app_launcher;
} WjzShell;
static WjzShell shell = {0};

static void close_panels(WjzShell *s) {
    gtk_revealer_set_reveal_child(s->nc_revealer, FALSE);
    gtk_revealer_set_reveal_child(s->qs_revealer, FALSE);
    gtk_widget_set_visible(s->backdrop, FALSE);
    wjz_capsule_collapse(s->capsule);
    wjz_search_overlay_hide(s->search_overlay);
}

static void toggle_nc(WjzShell *s) {
    gboolean open = !gtk_revealer_get_reveal_child(s->nc_revealer);
    if (open) { gtk_revealer_set_reveal_child(s->qs_revealer, FALSE); wjz_notification_center_toggle(s->nc); wjz_capsule_collapse(s->capsule); }
    gtk_revealer_set_reveal_child(s->nc_revealer, open); gtk_widget_set_visible(s->backdrop, open);
}

static void toggle_qs(WjzShell *s) {
    gboolean open = !gtk_revealer_get_reveal_child(s->qs_revealer);
    if (open) { gtk_revealer_set_reveal_child(s->nc_revealer, FALSE); wjz_capsule_collapse(s->capsule); }
    gtk_revealer_set_reveal_child(s->qs_revealer, open); gtk_widget_set_visible(s->backdrop, open);
}

void wjz_shell_toggle_quick_settings(void) { toggle_qs(&shell); }
void wjz_shell_toggle_notification_center(void) { toggle_nc(&shell); }

void wjz_shell_launch_app(const WjzAppInfo *info) {
    wjz_app_manager_launch(shell.app_mgr, info);
    if (shell.launcher_vis) { shell.launcher_vis = FALSE; gtk_widget_set_visible(GTK_WIDGET(shell.launcher), FALSE); }
    close_panels(&shell);
}

/* 获取 shell 的 AppLauncher (供动画完成回调使用) */
AppLauncher *wjz_shell_get_app_launcher(void) {
    return shell.app_launcher;
}

/* ── 系统提示对话框 API ── */

void wjz_shell_show_dialog(const char *title, const char *body, const char *icon,
                            WjzDialogOption *options, int num_options,
                            int timeout_seconds) {
    WjzDialogConfig config = {
        .title = title,
        .body = body,
        .icon_name = icon,
        .options = options,
        .num_options = num_options,
        .show_cancel = (num_options > 2),
        .timeout_seconds = timeout_seconds,
        .default_button = -1,
        .on_timeout = NULL,
        .timeout_data = NULL,
    };
    wjz_dialog_show(shell.dialog, shell.window, &config);
}

/* [FIX #4] 不再使用 static opts，每次动态分配 */
typedef struct {
    WjzDialogOption opts[2];
    void (*on_confirm)(int, gpointer);
    void (*on_cancel)(int, gpointer);
    gpointer user_data;
} ConfirmData;

static void confirm_opt_callback(int idx, gpointer d) {
    ConfirmData *cd = d;
    if (idx == 1 && cd->on_confirm) cd->on_confirm(idx, cd->user_data);
    else if (idx == 0 && cd->on_cancel) cd->on_cancel(idx, cd->user_data);
    g_free(cd);
}

void wjz_shell_show_confirm(const char *title, const char *body,
                             void (*on_confirm)(int, gpointer),
                             void (*on_cancel)(int, gpointer),
                             gpointer user_data,
                             int timeout_seconds) {
    /* 动态分配，避免 static 数组并发冲突 */
    ConfirmData *cd = g_new0(ConfirmData, 1);
    cd->on_confirm = on_confirm;
    cd->on_cancel = on_cancel;
    cd->user_data = user_data;

    cd->opts[0].label = "取消";
    cd->opts[0].style_class = NULL;
    cd->opts[0].callback = confirm_opt_callback;
    cd->opts[0].user_data = cd;
    cd->opts[1].label = "确认";
    cd->opts[1].style_class = NULL;
    cd->opts[1].callback = confirm_opt_callback;
    cd->opts[1].user_data = cd;

    WjzDialogConfig config = {
        .title = title,
        .body = body,
        .icon_name = "dialog-question-symbolic",
        .options = cd->opts,
        .num_options = 2,
        .show_cancel = FALSE,
        .timeout_seconds = timeout_seconds,
        .default_button = 0,
        .on_timeout = NULL,
        .timeout_data = NULL,
    };
    wjz_dialog_show(shell.dialog, shell.window, &config);
}

void wjz_shell_show_screen_settings(void) {
    wjz_screen_settings_show_dialog(shell.screen_settings, shell.window);
}

void wjz_shell_notify(const char *title, const char *body, const char *icon) {
    wjz_notify_daemon_show(shell.notify, title, body, icon);
    wjz_notification_center_add(shell.nc, "系统", title, body, icon);
    wjz_capsule_push_notification(shell.capsule, "系统", icon, title, body);
}

static double gsx; static gboolean swipe_hit;

static void on_drag_begin(GtkGestureDrag *g, double x, double y, gpointer d) { gsx = x; swipe_hit = FALSE; }
static void on_drag_update(GtkGestureDrag *g, double ox, double oy, gpointer d) {
    if (swipe_hit) return;
    if (oy > 50) { swipe_hit = TRUE; WjzShell *s = d; int w = gtk_widget_get_width(GTK_WIDGET(s->panel));
        if (gsx < w*0.4) toggle_nc(s); else if (gsx > w*0.6) toggle_qs(s); }
}

static void on_panel_click(GtkGestureClick *g, int n, double x, double y, gpointer d) {
    WjzShell *s = d; int w = gtk_widget_get_width(GTK_WIDGET(s->panel));
    if (x < w*0.4) toggle_nc(s); else if (x > w*0.6) toggle_qs(s);
}

static void on_backdrop_click(GtkGestureClick *g, int n, double x, double y, gpointer d) { close_panels(d); }

static gboolean on_key(GtkEventControllerKey *self, guint keyval, guint code, GdkModifierType state, gpointer d) {
    if (keyval == GDK_KEY_Super_L || keyval == GDK_KEY_Super_R) {
        shell.launcher_vis = !shell.launcher_vis;
        gtk_widget_set_visible(GTK_WIDGET(shell.launcher), shell.launcher_vis);
        if (shell.launcher_vis) { close_panels(&shell); wjz_launcher_refresh(shell.launcher); }
        return TRUE;
    }
    if (keyval == GDK_KEY_Escape) {
        if (shell.launcher_vis) { shell.launcher_vis = FALSE; gtk_widget_set_visible(GTK_WIDGET(shell.launcher), FALSE); return TRUE; }
        if (wjz_search_overlay_is_visible(shell.search_overlay)) { wjz_search_overlay_hide(shell.search_overlay); return TRUE; }
        if (gtk_revealer_get_reveal_child(shell.nc_revealer) || gtk_revealer_get_reveal_child(shell.qs_revealer)) { close_panels(&shell); return TRUE; }
    }
    /* Super+S → 全局搜索 */
    if (keyval == GDK_KEY_s && (state & GDK_SUPER_MASK)) {
        if (wjz_search_overlay_is_visible(shell.search_overlay))
            wjz_search_overlay_hide(shell.search_overlay);
        else {
            wjz_search_overlay_show(shell.search_overlay);
            close_panels(&shell);
        }
        return TRUE;
    }
    /* [FIX #6] 截图命令：用变量保存文件名，避免两次 date 产生不同时间戳 */
    if (keyval == GDK_KEY_Print) {
        if (state & GDK_SHIFT_MASK) {
            g_spawn_command_line_async(
                "bash -c 'f=/tmp/wjzos_ss_$(date +%Y%m%d_%H%M%S).png; grim -g \"$(slurp)\" \"$f\"'",
                NULL);
        } else {
            g_spawn_command_line_async(
                "bash -c 'f=/tmp/wjzos_ss_$(date +%Y%m%d_%H%M%S).png; grim \"$f\" && wl-copy < \"$f\"'",
                NULL);
        }
        return TRUE;
    }
    return FALSE;
}

static void apply_theme(const char *mode) {
    if (g_strcmp0(mode, "light") == 0) {
        GtkCssProvider *tp = gtk_css_provider_new();
        gtk_css_provider_load_from_string(tp,
            "window{background:#f5f4f2;}.panel{background:alpha(#ffffff,0.92);border-bottom-color:alpha(black,0.08);}"
            ".panel-time{color:#1a1a24;}.panel-title{color:#3366cc;}.panel-battery-pct{color:#6a6a7a;}"
            ".nav-bar{background:alpha(#ffffff,0.92);border-top-color:alpha(black,0.08);}"
            ".nav-btn{color:#6a6a7a;}.nav-btn:hover{background:alpha(black,0.06);color:#1a1a24;}"
            ".app-name{color:#3a3a4a;}.dim-label{color:#8a8a9a;}");
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(tp), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION+1);
        g_object_unref(tp);
    }
}

/* [FIX #1] 转义 shell 单引号，防止命令注入 */
static char *shell_escape(const char *s) {
    if (!s) return g_strdup("");
    GString *gs = g_string_sized_new(strlen(s) + 16);
    g_string_append_c(gs, '\'');
    for (const char *p = s; *p; p++) {
        if (*p == '\'') g_string_append(gs, "'\\''");
        else g_string_append_c(gs, *p);
    }
    g_string_append_c(gs, '\'');
    return g_string_free(gs, FALSE);
}

static void apply_wallpaper(void) {
    char *wp = read_setting("wallpaper.path", "");
    if (!wp || !wp[0]) { g_free(wp); return; }
    if (!g_file_test(wp, G_FILE_TEST_EXISTS)) { g_free(wp); return; }
    char *mode = read_setting("wallpaper.mode", "fill");
    /* [FIX #1] 使用 shell_escape 防止路径中的特殊字符注入 */
    char *wp_esc = shell_escape(wp);
    char *mode_esc = shell_escape(mode);
    char *cmd = g_strdup_printf("pkill swaybg; swaybg -i %s -m %s &", wp_esc, mode_esc);
    g_spawn_command_line_async(cmd, NULL);
    g_free(cmd); g_free(wp_esc); g_free(mode_esc); g_free(wp); g_free(mode);
}

static void on_settings_changed(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent e, gpointer d) {
    if (e != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT) return;
    char *cam = read_setting("display.camera_position", "top-center");
    wjz_panel_set_camera_position(shell.panel, cam); g_free(cam);
    char *th = read_setting("theme.mode", "dark"); apply_theme(th); g_free(th);
    apply_wallpaper();
}

static GtkRevealer *make_revealer(GtkWidget *child, GtkAlign h, int top) {
    GtkRevealer *r = GTK_REVEALER(gtk_revealer_new());
    gtk_revealer_set_transition_type(r, GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_revealer_set_transition_duration(r, 280);
    gtk_widget_set_halign(GTK_WIDGET(r), h);
    gtk_widget_set_valign(GTK_WIDGET(r), GTK_ALIGN_START);
    gtk_widget_set_margin_top(GTK_WIDGET(r), top);
    gtk_revealer_set_child(r, child);
    return r;
}

/* ── CSS ── */
static void load_css(void) {
    GtkCssProvider *p = gtk_css_provider_new();
    const char *path = "/opt/wjzos/shell/style.css";
    if (g_file_test(path, G_FILE_TEST_EXISTS)) gtk_css_provider_load_from_path(p, path);
    else gtk_css_provider_load_from_string(p,
        "*{font-family:\"Noto Sans CJK SC\",sans-serif;font-size:13px;color:#e8e6e3;}"
        "window{background:#08080c;}"
        ".panel{background:alpha(#1a1a24,0.92);border-bottom:1px solid alpha(white,0.06);min-height:44px;}"
        ".panel-time{font-size:14px;font-weight:600;color:#f0ece4;}"
        ".panel-title{font-size:14px;font-weight:700;color:#7eb8ff;}"
        ".panel-battery-pct{font-size:12px;color:#8a8a9a;}"
        ".camera-notch{background:#0a0a0a;border:1px solid alpha(white,0.15);border-radius:50%;}"
        ".panel-backdrop{background:alpha(black,0.35);}"
        ".nav-bar{background:alpha(#1a1a24,0.92);border-top:1px solid alpha(white,0.06);min-height:48px;}"
        ".nav-btn{background:transparent;border:none;border-radius:50%;min-width:44px;min-height:44px;font-size:18px;color:#8a8a9a;}"
        ".nav-btn:hover{background:alpha(white,0.08);color:#f0ece4;}"
        ".nav-btn-home{border:2px solid #8a8a9a;min-width:36px;min-height:36px;font-size:14px;}"
        /* ── 小米超级岛风格 · 三岛共存 ── */
        ".si-root{margin-top:2px;}"
        ".si-pill{"
        "  background:rgba(0,0,0,0.85);"
        "  border:1px solid alpha(white,0.08);"
        "  border-radius:20px;"
        "  min-height:38px;"
        "  backdrop-filter:blur(20px);"
        "  box-shadow:0 2px 12px alpha(black,0.4);"
        "  transition:all 350ms cubic-bezier(0.34,1.56,0.64,1);"
        "}"
        ".si-pill-center{"
        "  background:rgba(0,0,0,0.9);"
        "  border:1.5px solid alpha(white,0.1);"
        "}"
        ".si-camera{"
        "  background:#0a0a0a;"
        "  border:1.5px solid alpha(white,0.12);"
        "  border-radius:50%;"
        "}"
        ".si-title{font-size:12px;font-weight:600;color:#f0ece4;}"
        ".si-subtitle{font-size:10px;color:alpha(white,0.5);margin-top:1px;}"
        ".si-detail{font-size:11px;color:#8a8a9a;}"
        ".si-progress{min-height:3px;max-height:3px;margin-top:3px;border-radius:1.5px;}"
        ".si-progress trough{background:alpha(white,0.08);border-radius:1.5px;min-height:3px;}"
        ".si-progress progress{background:#7eb8ff;border-radius:1.5px;min-height:3px;}"
        ".si-ctrl-btn{"
        "  background:alpha(white,0.08);border:none;border-radius:50%;"
        "  min-width:24px;min-height:24px;padding:0;color:#e8e6e3;"
        "  transition:all 150ms ease;"
        "}"
        ".si-ctrl-btn:hover{background:alpha(white,0.18);color:#fff;}"
        ".si-close-btn{"
        "  background:transparent;border:none;border-radius:50%;"
        "  min-width:20px;min-height:20px;padding:0;color:alpha(white,0.3);"
        "  transition:all 150ms ease;"
        "}"
        ".si-close-btn:hover{background:alpha(#ff6b6b,0.2);color:#ff6b6b;}"
        ".notify-center{background:alpha(#14141e,0.97);border:1px solid alpha(white,0.08);border-top:none;border-bottom-left-radius:20px;border-bottom-right-radius:20px;min-width:380px;}"
        ".nc-header-title{font-size:15px;font-weight:700;color:#f0ece4;}"
        ".nc-clear-btn{background:transparent;border:none;color:#7eb8ff;font-size:12px;padding:4px 12px;border-radius:8px;}"
        ".nc-clear-btn:hover{background:alpha(#7eb8ff,0.12);}"
        ".nc-separator{background:alpha(white,0.06);margin:0 12px;}"
        ".nc-list{padding:4px 0;}"
        ".notify-card{background:alpha(white,0.03);border-radius:12px;padding:12px;margin:4px 8px;}"
        ".notify-card:hover{background:alpha(white,0.06);}"
        ".notify-app-name{font-size:11px;color:#7eb8ff;font-weight:600;}"
        ".notify-time-label{font-size:10px;color:#6a6a7a;}"
        ".notify-title-label{font-size:13px;font-weight:600;color:#e8e6e3;}"
        ".notify-body-label{font-size:12px;color:#8a8a9a;}"
        ".notify-dismiss-btn{background:transparent;border:none;border-radius:50%;min-width:22px;min-height:22px;padding:0;color:#6a6a7a;}"
        ".notify-dismiss-btn:hover{background:alpha(#ff6b6b,0.2);color:#ff6b6b;}"
        ".nc-empty-icon{color:#3a3a4a;}"
        ".nc-empty-title{font-size:16px;color:#5a5a6a;font-weight:600;}"
        ".nc-empty-subtitle{font-size:13px;color:#3a3a4a;}"
        ".qs-panel{background:alpha(#16161e,0.97);border:1px solid alpha(white,0.08);border-top:none;border-bottom-left-radius:20px;border-bottom-right-radius:20px;padding:16px;min-width:340px;}"
        ".qs-toggle{background:alpha(white,0.05);border:1px solid alpha(white,0.06);border-radius:14px;padding:12px 8px;min-height:64px;}"
        ".qs-toggle:checked{background:alpha(#7eb8ff,0.2);border-color:alpha(#7eb8ff,0.4);color:#7eb8ff;}"
        ".launcher-backdrop{background:alpha(black,0.6);}"
        ".launcher-content{background:alpha(#12121c,0.95);border-top-left-radius:20px;border-top-right-radius:20px;}"
        ".launcher-search{background:alpha(white,0.06);border:1px solid alpha(white,0.08);border-radius:12px;padding:8px 16px;font-size:14px;}"
        ".app-button{background:transparent;border:none;border-radius:16px;padding:8px;}"
        ".app-button:hover{background:alpha(white,0.06);}"
        ".app-name{font-size:11px;color:#c8c6c3;}"
        ".app-tag-android{background:alpha(#7eff8a,0.15);color:#7eff8a;font-size:9px;padding:1px 6px;border-radius:4px;}"
        ".app-tag-windows{background:alpha(#7eb8ff,0.15);color:#7eb8ff;font-size:9px;padding:1px 6px;border-radius:4px;}"
        ".app-tag-native{background:alpha(#a0a0b0,0.12);color:#a0a0b0;font-size:9px;padding:1px 6px;border-radius:4px;font-weight:600;}"
        ".app-ctx-vbox{min-width:240px;}"
        ".app-ctx-name{font-size:15px;font-weight:700;color:#f0ece4;}"
        ".app-ctx-sep{background:alpha(white,0.06);margin:4px 12px;}"
        ".app-ctx-item{background:transparent;border:none;border-radius:10px;margin:2px 8px;}"
        ".app-ctx-item:hover{background:alpha(white,0.06);}"
        ".app-ctx-item-destructive{background:transparent;border:none;border-radius:10px;margin:2px 8px;color:#ff6b6b;}"
        ".app-ctx-item-destructive:hover{background:alpha(#ff6b6b,0.1);}"
        ".launcher-toast{background:alpha(#2a2a3a,0.95);color:#e8e6e3;font-size:13px;padding:10px 24px;border-radius:20px;border:1px solid alpha(white,0.08);}"
        ".notification{background:alpha(#1a1a24,0.96);border:1px solid alpha(white,0.1);border-radius:16px;padding:12px 16px;}"
        ".lockscreen-bg{background:linear-gradient(170deg,#0a0a1a,#0d1b2a 30%,#1b2838 60%,#0a0a1a);}"
        ".lock-time{font-size:72px;font-weight:200;color:#f0ece4;}"
        ".lock-date{font-size:16px;color:#8a8a9a;}"
        /* ── 全局搜索 ── */
        ".search-overlay-bg{background:transparent;}"
        ".search-backdrop{background:alpha(black,0.55);}"
        ".search-content{background:alpha(#12121c,0.96);border-bottom-left-radius:24px;border-bottom-right-radius:24px;padding:16px;padding-top:8px;}"
        ".search-bar{margin-bottom:4px;}"
        ".search-input{background:alpha(white,0.06);border:1px solid alpha(white,0.1);border-radius:12px;padding:10px 16px;font-size:15px;min-height:40px;}"
        ".search-input:focus{border-color:alpha(#7eb8ff,0.5);background:alpha(white,0.08);}"
        ".mode-toggle{background:alpha(#7eb8ff,0.15);border:1px solid alpha(#7eb8ff,0.3);border-radius:12px;padding:8px 14px;font-size:13px;font-weight:600;color:#7eb8ff;min-width:72px;}"
        ".mode-toggle:hover{background:alpha(#7eb8ff,0.25);}"
        ".mode-ai{background:alpha(#a78bfa,0.2);border-color:alpha(#a78bfa,0.4);color:#a78bfa;}"
        ".mode-search{background:alpha(#7eb8ff,0.15);border-color:alpha(#7eb8ff,0.3);color:#7eb8ff;}"
        ".search-mode-label{font-size:11px;color:#6a6a7a;}"
        ".search-group-header{font-size:12px;font-weight:700;color:#7eb8ff;margin-bottom:4px;}"
        ".search-result-row{background:transparent;border-radius:12px;padding:8px 12px;}"
        ".search-result-row:hover{background:alpha(white,0.06);}"
        ".search-result-title{font-size:14px;font-weight:500;color:#e8e6e3;}"
        ".search-result-subtitle{font-size:11px;color:#6a6a7a;}"
        ".search-tag-app{background:alpha(#7eb8ff,0.15);color:#7eb8ff;font-size:10px;padding:2px 8px;border-radius:6px;font-weight:600;}"
        ".search-tag-setting{background:alpha(#f0c674,0.15);color:#f0c674;font-size:10px;padding:2px 8px;border-radius:6px;font-weight:600;}"
        ".search-tag-web{background:alpha(#7eff8a,0.15);color:#7eff8a;font-size:10px;padding:2px 8px;border-radius:6px;font-weight:600;}"
        ".search-tag-ai{background:alpha(#a78bfa,0.2);color:#a78bfa;font-size:10px;padding:2px 8px;border-radius:6px;font-weight:600;}"
        ".search-empty-icon{color:#3a3a4a;}"
        ".search-empty-label{font-size:14px;color:#5a5a6a;}"
        /* ── AI 对话 ── */
        ".chat-bubble-user{background:alpha(#7eb8ff,0.15);border-radius:16px 16px 4px 16px;padding:10px 14px;}"
        ".chat-bubble-ai{background:alpha(white,0.05);border:1px solid alpha(white,0.06);border-radius:16px 16px 16px 4px;padding:10px 14px;}"
        ".chat-text-user{font-size:13px;color:#e8e6e3;}"
        ".chat-text-ai{font-size:13px;color:#c8c6c3;}"
        ".chat-action-box{background:alpha(#a78bfa,0.1);border:1px solid alpha(#a78bfa,0.2);border-radius:8px;padding:6px 10px;margin-top:6px;}"
        ".chat-action-label{font-size:11px;color:#a78bfa;font-weight:600;}"
        ".chat-action-progress{margin-left:8px;}"
        ".ai-input-bar{margin-top:8px;}"
        ".ai-input{background:alpha(white,0.06);border:1px solid alpha(white,0.1);border-radius:12px;padding:10px 16px;font-size:14px;}"
        ".ai-input:focus{border-color:alpha(#a78bfa,0.5);}"
        ".ai-send-btn{background:alpha(#a78bfa,0.2);border:1px solid alpha(#a78bfa,0.3);border-radius:12px;min-width:44px;min-height:44px;color:#a78bfa;}"
        ".ai-send-btn:hover{background:alpha(#a78bfa,0.35);}"
    );
    GdkDisplay *d = gdk_display_get_default();
    if (d) gtk_style_context_add_provider_for_display(d, GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
}

static void on_search_drag_update(GtkGestureDrag *g, double ox, double oy, gpointer d) {
    WjzShell *s = d;
    if (oy > 60 && !wjz_search_overlay_is_visible(s->search_overlay)) {
        wjz_search_overlay_show(s->search_overlay);
    }
}

static gboolean on_ready_notify(gpointer d) {
    wjz_capsule_push_notification(WJZ_CAPSULE(d), "WJZOS", "preferences-system-symbolic",
        "系统就绪", "点击胶囊查看详情，长按清除");
    return G_SOURCE_REMOVE;
}

static void on_activate(AdwApplication *app, gpointer d) {
    load_css();
    char *cam = read_setting("display.camera_position", "top-center");
    char *th = read_setting("theme.mode", "dark");

    shell.window = GTK_WINDOW(adw_application_window_new(app));
    gtk_window_set_title(shell.window, "WJZOS Shell");
    gtk_window_set_decorated(shell.window, FALSE);
    gtk_window_fullscreen(shell.window);

    shell.overlay = GTK_OVERLAY(gtk_overlay_new());
    GtkWidget *main = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    shell.panel = wjz_panel_new(cam); g_free(cam);
    gtk_box_append(GTK_BOX(main), GTK_WIDGET(shell.panel));

    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(content, TRUE); gtk_widget_set_hexpand(content, TRUE);
    gtk_box_append(GTK_BOX(main), content);

    shell.nav_bar = wjz_nav_bar_new();
    gtk_box_append(GTK_BOX(main), GTK_WIDGET(shell.nav_bar));
    gtk_overlay_set_child(shell.overlay, main);

    shell.backdrop = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(shell.backdrop, "panel-backdrop");
    gtk_widget_set_vexpand(shell.backdrop, TRUE); gtk_widget_set_hexpand(shell.backdrop, TRUE);
    gtk_widget_set_visible(shell.backdrop, FALSE);
    gtk_overlay_add_overlay(shell.overlay, shell.backdrop);
    GtkGestureClick *bd = GTK_GESTURE_CLICK(gtk_gesture_click_new());
    g_signal_connect(bd, "pressed", G_CALLBACK(on_backdrop_click), &shell);
    gtk_widget_add_controller(shell.backdrop, GTK_EVENT_CONTROLLER(bd));

    shell.capsule = wjz_capsule_new();
    gtk_widget_set_margin_top(GTK_WIDGET(shell.capsule), 44);
    gtk_widget_set_valign(GTK_WIDGET(shell.capsule), GTK_ALIGN_START);
    gtk_overlay_add_overlay(shell.overlay, GTK_WIDGET(shell.capsule));

    shell.mpris = wjz_mpris_monitor_new(shell.capsule);
    shell.charger = wjz_charging_monitor_new(shell.capsule);
    shell.recorder = wjz_recording_monitor_new(shell.capsule);

    shell.app_mgr = wjz_app_manager_new();
    shell.nc = wjz_notification_center_new();
    shell.nc_revealer = make_revealer(GTK_WIDGET(shell.nc), GTK_ALIGN_START, 44);
    gtk_overlay_add_overlay(shell.overlay, GTK_WIDGET(shell.nc_revealer));

    shell.qs = wjz_quick_settings_new();
    shell.qs_revealer = make_revealer(GTK_WIDGET(shell.qs), GTK_ALIGN_END, 44);
    gtk_overlay_add_overlay(shell.overlay, GTK_WIDGET(shell.qs_revealer));

    shell.launcher = wjz_launcher_new(shell.app_mgr);
    gtk_widget_set_visible(GTK_WIDGET(shell.launcher), FALSE);
    gtk_overlay_add_overlay(shell.overlay, GTK_WIDGET(shell.launcher));

    /* 初始化应用启动动画 */
    shell.app_launcher = app_launcher_new(shell.window, shell.overlay);
    wjz_launcher_set_app_launcher(shell.launcher, shell.app_launcher);

    /* 桌面下滑手势 → 打开全局搜索 */
    GtkGestureDrag *search_drag = GTK_GESTURE_DRAG(gtk_gesture_drag_new());
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(search_drag), GDK_BUTTON_PRIMARY);
    g_signal_connect(search_drag, "drag-begin", G_CALLBACK(on_drag_begin), &shell);
    g_signal_connect(search_drag, "drag-update", G_CALLBACK(on_search_drag_update), &shell);
    gtk_widget_add_controller(content, GTK_EVENT_CONTROLLER(search_drag));

    shell.notify = wjz_notify_daemon_new();
    gtk_overlay_add_overlay(shell.overlay, GTK_WIDGET(shell.notify));

    shell.lock = wjz_lock_screen_new();
    gtk_widget_set_visible(GTK_WIDGET(shell.lock), FALSE);
    gtk_overlay_add_overlay(shell.overlay, GTK_WIDGET(shell.lock));

    shell.dialog = wjz_dialog_new();
    gtk_overlay_add_overlay(shell.overlay, GTK_WIDGET(shell.dialog));

    shell.screen_settings = wjz_screen_settings_new();
    gtk_overlay_add_overlay(shell.overlay, GTK_WIDGET(shell.screen_settings));

    /* 全局搜索覆盖层 */
    shell.search_overlay = wjz_search_overlay_new(shell.app_mgr, shell.capsule);
    gtk_widget_set_visible(GTK_WIDGET(shell.search_overlay), FALSE);
    gtk_overlay_add_overlay(shell.overlay, GTK_WIDGET(shell.search_overlay));

    GtkGestureDrag *drag = GTK_GESTURE_DRAG(gtk_gesture_drag_new());
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), GDK_BUTTON_PRIMARY);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(on_drag_begin), &shell);
    g_signal_connect(drag, "drag-update", G_CALLBACK(on_drag_update), &shell);
    gtk_widget_add_controller(GTK_WIDGET(shell.panel), GTK_EVENT_CONTROLLER(drag));
    GtkGestureClick *pc = GTK_GESTURE_CLICK(gtk_gesture_click_new());
    g_signal_connect(pc, "pressed", G_CALLBACK(on_panel_click), &shell);
    gtk_widget_add_controller(GTK_WIDGET(shell.panel), GTK_EVENT_CONTROLLER(pc));

    GtkEventControllerKey *kc = GTK_EVENT_CONTROLLER_KEY(gtk_event_controller_key_new());
    g_signal_connect(kc, "key-pressed", G_CALLBACK(on_key), NULL);
    gtk_widget_add_controller(GTK_WIDGET(shell.window), GTK_EVENT_CONTROLLER(kc));

    GFile *sf = g_file_new_for_path("/opt/wjzos/config/settings.json");
    GError *err = NULL;
    shell.settings_mon = g_file_monitor_file(sf, G_FILE_MONITOR_NONE, NULL, &err);
    if (shell.settings_mon) g_signal_connect(shell.settings_mon, "changed", G_CALLBACK(on_settings_changed), NULL);
    if (err) g_clear_error(&err);
    g_object_unref(sf);

    apply_theme(th); g_free(th); apply_wallpaper();

    g_timeout_add(1500, (GSourceFunc)on_ready_notify, shell.capsule);

    gtk_window_set_child(shell.window, GTK_WIDGET(shell.overlay));
    gtk_window_present(shell.window);
}

int main(int argc, char **argv) {
    adw_init();
    AdwApplication *app = adw_application_new("org.wjzos.shell", G_APPLICATION_FLAGS_NONE);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    int s = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app); return s;
}
