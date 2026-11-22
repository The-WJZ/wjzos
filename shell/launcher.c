#include "launcher.h"
#include "app-launcher.h"
#include "gtk-compat.h"
#include <string.h>

struct _WjzLauncher {
    GtkWidget      parent;
    GtkSearchEntry *search;
    GtkFlowBox     *flow;
    WjzAppManager  *mgr;
    GPtrArray      *all_apps;
    GtkListBox     *context_menu;
    GtkPopover     *popover;
    GtkLabel       *ctx_name;
    GtkWidget      *ctx_run_btn;
    GtkWidget      *ctx_run_native_btn;
    GtkWidget      *ctx_run_compat_btn;
    GtkWidget      *ctx_locate_btn;
    GtkWidget      *ctx_uninstall_btn;
    GtkWidget      *toast;
    GtkLabel       *toast_label;
    guint           toast_id;
    const WjzAppInfo *ctx_app;
    AppLauncher    *app_launcher;
};

G_DEFINE_TYPE(WjzLauncher, wjz_launcher, GTK_TYPE_WIDGET)

extern void wjz_shell_launch_app(const WjzAppInfo *info);

/* [FIX #1] Shell 转义辅助函数 */
static char *shell_escape(const char *s) {
    if (!s) return g_strdup("''");
    GString *gs = g_string_sized_new(strlen(s) + 16);
    g_string_append_c(gs, '\'');
    for (const char *p = s; *p; p++) {
        if (*p == '\'') g_string_append(gs, "'\\''");
        else g_string_append_c(gs, *p);
    }
    g_string_append_c(gs, '\'');
    return g_string_free(gs, FALSE);
}

static void filter_apps(WjzLauncher *self, const char *query) {
    gtk_flow_box_remove_all(self->flow);
    const char *q = query ? query : "";
    for (guint i = 0; i < self->all_apps->len; i++) {
        const WjzAppInfo *a = g_ptr_array_index(self->all_apps, i);
        if (q[0] && !g_strstr_len(a->display_name, -1, q) &&
            !g_strstr_len(a->name, -1, q))
            continue;

        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_set_size_request(box, 80, -1);
        gtk_widget_add_css_class(box, "app-button");

        const char *icon = a->icon_name && a->icon_name[0] ? a->icon_name : "application-x-executable-symbolic";
        GtkWidget *img = gtk_image_new_from_icon_name(icon);
        gtk_image_set_pixel_size(GTK_IMAGE(img), 48);
        gtk_box_append(GTK_BOX(box), img);

        GtkWidget *name = gtk_label_new(a->display_name);
        gtk_widget_add_css_class(name, "app-name");
        gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
        gtk_label_set_single_line_mode(GTK_LABEL(name), TRUE);
        gtk_box_append(GTK_BOX(box), name);

        const char *tag_cls = "app-tag-native";
        if (a->type == WJZ_APP_ANDROID) tag_cls = "app-tag-android";
        else if (a->type == WJZ_APP_WINDOWS) tag_cls = "app-tag-windows";

        GtkWidget *tag = gtk_label_new(wjz_app_type_str(a->type));
        gtk_widget_add_css_class(tag, tag_cls);
        gtk_box_append(GTK_BOX(box), tag);

        g_object_set_data(G_OBJECT(box), "app-info", (gpointer)a);
        gtk_flow_box_append(self->flow, box);
    }
}

static void on_search_changed(GtkSearchEntry *e, gpointer data) {
    filter_apps((WjzLauncher *)data, gtk_editable_get_text(GTK_EDITABLE(e)));
}

/* 动画完成回调: 实际启动应用 */
typedef struct {
    WjzAppInfo info;
    WjzLauncher *launcher;
} AnimLaunchData;

static void on_anim_launch_complete(gpointer data) {
    AnimLaunchData *ald = data;
    wjz_shell_launch_app(&ald->info);
    /* 释放深拷贝的字符串 */
    g_free(ald->info.name);
    g_free(ald->info.display_name);
    g_free(ald->info.icon_name);
    g_free(ald->info.exec_cmd);
    g_free(ald->info.desktop_file);
    g_free(ald);
}

static void on_flow_activate(GtkFlowBox *fb, GtkFlowBoxChild *child, gpointer data) {
    WjzLauncher *self = data;
    GtkWidget *box = gtk_flow_box_child_get_child(child);
    const WjzAppInfo *app = g_object_get_data(G_OBJECT(box), "app-info");
    if (!app) return;

    if (self->app_launcher && !app_launcher_is_animating(self->app_launcher)) {
        /* 获取图标在屏幕上的位置 */
        graphene_rect_t bounds;
        gtk_widget_compute_bounds(box, gtk_widget_get_root(box), &bounds);

        int icon_x = (int)bounds.origin.x;
        int icon_y = (int)bounds.origin.y;
        int icon_w = (int)bounds.size.width;
        int icon_h = (int)bounds.size.height;

        /* 深拷贝 app info (动画期间原始数据可能被释放) */
        AnimLaunchData *ald = g_new0(AnimLaunchData, 1);
        ald->info.name         = g_strdup(app->name);
        ald->info.display_name = g_strdup(app->display_name);
        ald->info.icon_name    = g_strdup(app->icon_name);
        ald->info.exec_cmd     = g_strdup(app->exec_cmd);
        ald->info.desktop_file = g_strdup(app->desktop_file);
        ald->info.type         = app->type;
        ald->launcher          = self;

        app_launcher_set_on_complete(self->app_launcher,
                                     on_anim_launch_complete, ald);

        app_launcher_launch(self->app_launcher, app,
                            icon_x, icon_y, icon_w, icon_h);
    } else {
        /* 回退: 无动画启动 */
        wjz_shell_launch_app(app);
    }
}

static gboolean _toast_hide_cb(gpointer d) {
    WjzLauncher *s = d;
    gtk_widget_set_visible(s->toast, FALSE);
    s->toast_id = 0;
    return G_SOURCE_REMOVE;
}

static void show_toast(WjzLauncher *self, const char *msg, int ms) {
    if (self->toast_id) { g_source_remove(self->toast_id); self->toast_id = 0; }
    gtk_label_set_text(self->toast_label, msg);
    gtk_widget_set_visible(self->toast, TRUE);
    self->toast_id = g_timeout_add(ms, (GSourceFunc)_toast_hide_cb, self);
}

static void update_context_menu(WjzLauncher *self) {
    const WjzAppInfo *app = self->ctx_app;
    gtk_label_set_text(self->ctx_name, app->display_name);
    char loc[512];
    snprintf(loc, sizeof(loc), "定位: %s", app->desktop_file ? app->desktop_file : app->name);
    gtk_button_set_label(GTK_BUTTON(self->ctx_locate_btn), loc);

    gboolean has_compat = FALSE;
    if (app->type == WJZ_APP_NATIVE) {
        for (guint i = 0; i < self->all_apps->len; i++) {
            const WjzAppInfo *other = g_ptr_array_index(self->all_apps, i);
            if (other->type != WJZ_APP_NATIVE && strcmp(other->name, app->name) == 0) {
                has_compat = TRUE; break;
        }
            }

    }
    gtk_widget_set_visible(self->ctx_run_compat_btn, has_compat);
    gtk_widget_set_visible(self->ctx_run_native_btn, app->type != WJZ_APP_NATIVE);
    gtk_widget_set_visible(self->ctx_uninstall_btn, app->type != WJZ_APP_NATIVE);
}

static void on_ctx_run(GtkButton *b, gpointer d) {
    WjzLauncher *self = d;
    wjz_shell_launch_app(self->ctx_app);
    gtk_popover_popdown(self->popover);
}

static void on_ctx_run_native(GtkButton *b, gpointer d) {
    WjzLauncher *self = d;
    for (guint i = 0; i < self->all_apps->len; i++) {
        const WjzAppInfo *a = g_ptr_array_index(self->all_apps, i);
        if (a->type == WJZ_APP_NATIVE && strcmp(a->name, self->ctx_app->name) == 0) {
            wjz_shell_launch_app(a); break;
        }
    }
    gtk_popover_popdown(self->popover);
}

static void on_ctx_run_compat(GtkButton *b, gpointer d) {
    WjzLauncher *self = d;
    for (guint i = 0; i < self->all_apps->len; i++) {
        const WjzAppInfo *a = g_ptr_array_index(self->all_apps, i);
        if (a->type != WJZ_APP_NATIVE && strcmp(a->name, self->ctx_app->name) == 0) {
            wjz_shell_launch_app(a); break;
        }
    }
    gtk_popover_popdown(self->popover);
}

static void on_ctx_locate(GtkButton *b, gpointer d) {
    WjzLauncher *self = d;
    const WjzAppInfo *app = self->ctx_app;
    /* [FIX #1] 使用 shell_escape 防止命令注入 */
    char *escaped = shell_escape(app->desktop_file ? app->desktop_file : "/usr/share/applications");
    char *cmd = g_strdup_printf("xdg-open %s &", escaped);
    g_spawn_command_line_async(cmd, NULL);
    g_free(cmd); g_free(escaped);
    gtk_popover_popdown(self->popover);
}

static void on_ctx_uninstall(GtkButton *b, gpointer d) {
    WjzLauncher *self = d;
    const WjzAppInfo *app = self->ctx_app;
    if (app->type == WJZ_APP_ANDROID) {
        /* [FIX #1] 使用 shell_escape 防止包名注入 */
        char *escaped = shell_escape(app->name);
        char *cmd = g_strdup_printf("waydroid app remove %s", escaped);
        g_spawn_command_line_async(cmd, NULL);
        g_free(cmd); g_free(escaped);
        show_toast(self, "已请求卸载 (Android)", 3000);
    } else if (app->type == WJZ_APP_WINDOWS) {
        show_toast(self, "兼容层应用已移除", 3000);
        if (app->desktop_file) unlink(app->desktop_file);
    }
    wjz_app_manager_refresh(self->mgr);
    wjz_launcher_refresh(self);
    gtk_popover_popdown(self->popover);
}

static void on_long_press(GtkGestureLongPress *g, double x, double y, gpointer data) {
    WjzLauncher *self = data;
    GtkWidget *target = GTK_WIDGET(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g)));
    for (GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(self->flow));
         child; child = gtk_widget_get_next_sibling(child)) {
        if (!GTK_IS_FLOW_BOX_CHILD(child)) continue;
        GtkWidget *box = gtk_flow_box_child_get_child(GTK_FLOW_BOX_CHILD(child));
        if (!box) continue;
        const WjzAppInfo *app = g_object_get_data(G_OBJECT(box), "app-info");
        if (app && (box == target || gtk_widget_is_ancestor(target, box))) {
            self->ctx_app = app;
            update_context_menu(self);
            GdkRectangle r = {(int)x, (int)y, 1, 1};
            gtk_popover_set_pointing_to(self->popover, &r);
            gtk_popover_set_parent(self->popover, GTK_WIDGET(self->flow));
            gtk_popover_popup(self->popover);
            break;
        }
    }
}

static void wjz_launcher_init(WjzLauncher *self) {
    GtkWidget *overlay = gtk_overlay_new();
    gtk_widget_add_css_class(overlay, "launcher-backdrop");
    gtk_widget_set_parent(overlay, GTK_WIDGET(self));

    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(content, "launcher-content");
    gtk_widget_set_valign(content, GTK_ALIGN_END);
    gtk_widget_set_vexpand(content, TRUE);
    gtk_widget_set_margin_start(content, 32);
    gtk_widget_set_margin_end(content, 32);
    gtk_widget_set_margin_bottom(content, 0);

    self->search = GTK_SEARCH_ENTRY(gtk_search_entry_new());
    gtk_search_entry_set_placeholder_text(self->search, "搜索应用...");
    gtk_widget_add_css_class(GTK_WIDGET(self->search), "launcher-search");
    gtk_widget_set_margin_top(GTK_WIDGET(self->search), 20);
    gtk_widget_set_margin_start(GTK_WIDGET(self->search), 20);
    gtk_widget_set_margin_end(GTK_WIDGET(self->search), 20);
    gtk_widget_set_margin_bottom(GTK_WIDGET(self->search), 16);
    g_signal_connect(self->search, "search-changed", G_CALLBACK(on_search_changed), self);
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(self->search));

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    self->flow = GTK_FLOW_BOX(gtk_flow_box_new());
    gtk_flow_box_set_selection_mode(self->flow, GTK_SELECTION_NONE);
    gtk_flow_box_set_min_children_per_line(self->flow, 4);
    gtk_flow_box_set_max_children_per_line(self->flow, 10);
    gtk_flow_box_set_column_spacing(self->flow, 8);
    gtk_flow_box_set_row_spacing(self->flow, 8);
    gtk_widget_set_margin_start(GTK_WIDGET(self->flow), 20);
    gtk_widget_set_margin_end(GTK_WIDGET(self->flow), 20);
    gtk_widget_set_margin_bottom(GTK_WIDGET(self->flow), 20);
    g_signal_connect(self->flow, "child-activated", G_CALLBACK(on_flow_activate), self);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(self->flow));
    gtk_box_append(GTK_BOX(content), scroll);

    self->toast = gtk_label_new("");
    gtk_widget_add_css_class(self->toast, "launcher-toast");
    gtk_widget_set_visible(self->toast, FALSE);
    gtk_widget_set_halign(self->toast, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(self->toast, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(self->toast, 24);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), self->toast);

    gtk_overlay_set_child(GTK_OVERLAY(overlay), content);

    self->popover = GTK_POPOVER(gtk_popover_new());
    gtk_popover_set_autohide(self->popover, TRUE);
    GtkWidget *ctx_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(ctx_box, "app-ctx-vbox");

    self->ctx_name = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(self->ctx_name), "app-ctx-name");
    gtk_box_append(GTK_BOX(ctx_box), GTK_WIDGET(self->ctx_name));

    GtkWidget *sep = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_size_request(sep, -1, 1);
    gtk_widget_add_css_class(sep, "app-ctx-sep");
    gtk_box_append(GTK_BOX(ctx_box), sep);

    self->ctx_run_btn = gtk_button_new_with_label("打开");
    gtk_widget_add_css_class(self->ctx_run_btn, "app-ctx-item");
    g_signal_connect(self->ctx_run_btn, "clicked", G_CALLBACK(on_ctx_run), self);
    gtk_box_append(GTK_BOX(ctx_box), self->ctx_run_btn);

    self->ctx_run_native_btn = gtk_button_new_with_label("用原生方式打开");
    gtk_widget_add_css_class(self->ctx_run_native_btn, "app-ctx-item");
    g_signal_connect(self->ctx_run_native_btn, "clicked", G_CALLBACK(on_ctx_run_native), self);
    gtk_box_append(GTK_BOX(ctx_box), self->ctx_run_native_btn);

    self->ctx_run_compat_btn = gtk_button_new_with_label("用兼容层打开");
    gtk_widget_add_css_class(self->ctx_run_compat_btn, "app-ctx-item");
    g_signal_connect(self->ctx_run_compat_btn, "clicked", G_CALLBACK(on_ctx_run_compat), self);
    gtk_box_append(GTK_BOX(ctx_box), self->ctx_run_compat_btn);

    self->ctx_locate_btn = gtk_button_new_with_label("定位");
    gtk_widget_add_css_class(self->ctx_locate_btn, "app-ctx-item");
    g_signal_connect(self->ctx_locate_btn, "clicked", G_CALLBACK(on_ctx_locate), self);
    gtk_box_append(GTK_BOX(ctx_box), self->ctx_locate_btn);

    self->ctx_uninstall_btn = gtk_button_new_with_label("卸载");
    gtk_widget_add_css_class(self->ctx_uninstall_btn, "app-ctx-item-destructive");
    g_signal_connect(self->ctx_uninstall_btn, "clicked", G_CALLBACK(on_ctx_uninstall), self);
    gtk_box_append(GTK_BOX(ctx_box), self->ctx_uninstall_btn);

    gtk_popover_set_child(self->popover, ctx_box);

    GtkGestureLongPress *lp = GTK_GESTURE_LONG_PRESS(gtk_gesture_long_press_new());
    gtk_gesture_long_press_set_delay_factor(lp, 1.2);
    g_signal_connect(lp, "pressed", G_CALLBACK(on_long_press), self);
    gtk_widget_add_controller(GTK_WIDGET(self->flow), GTK_EVENT_CONTROLLER(lp));
}

static void wjz_launcher_dispose(GObject *obj) {
    WjzLauncher *self = WJZ_LAUNCHER(obj);
    if (self->toast_id) { g_source_remove(self->toast_id); self->toast_id = 0; }
    GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(self));
    if (child) gtk_widget_unparent(child);
    if (self->popover) { gtk_popover_popdown(self->popover); g_object_unref(self->popover); self->popover = NULL; }
    G_OBJECT_CLASS(wjz_launcher_parent_class)->dispose(obj);
}

static void wjz_launcher_class_init(WjzLauncherClass *klass) {
    G_OBJECT_CLASS(klass)->dispose = wjz_launcher_dispose;
}

WjzLauncher *wjz_launcher_new(WjzAppManager *mgr) {
    WjzLauncher *self = g_object_new(WJZ_TYPE_LAUNCHER, NULL);
    self->mgr = mgr;
    return self;
}

void wjz_launcher_set_app_launcher(WjzLauncher *self, AppLauncher *launcher) {
    self->app_launcher = launcher;
}

void wjz_launcher_refresh(WjzLauncher *self) {
    if (self->all_apps) g_ptr_array_free(self->all_apps, TRUE);
    self->all_apps = wjz_app_manager_list_all(self->mgr);
    filter_apps(self, gtk_editable_get_text(GTK_EDITABLE(self->search)));
}
