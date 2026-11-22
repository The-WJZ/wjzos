/*
 * updater.c — WJZOS 系统更新 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.up-window { background: @theme_bg_color; }
.up-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.up-status { margin: 16px; padding: 24px; border-radius: 16px; text-align: center; }
.up-status-ok { background: alpha(#34C759, 0.08); border: 1px solid alpha(#34C759, 0.2); }
.up-status-update { background: alpha(#FF9F0A, 0.08); border: 1px solid alpha(#FF9F0A, 0.2); }
.up-status-icon { font-size: 48px; margin-bottom: 8px; }
.up-status-text { font-size: 20px; font-weight: 600; }
.up-status-detail { font-size: 13px; opacity: 0.6; margin-top: 4px; }
.up-progress { margin: 0 16px; min-height: 6px; border-radius: 3px; background: alpha(@borders, 0.2); }
.up-progress-fill { min-height: 6px; border-radius: 3px; background: @accent_bg_color; }
.up-btn { margin: 8px 16px; padding: 14px; border-radius: 12px; font-size: 16px; font-weight: 600; text-align: center; }
.up-check-btn { background: @accent_bg_color; color: @accent_fg_color; }
.up-install-btn { background: #34C759; color: white; }
.up-changelog { margin: 16px; padding: 16px; background: @card_bg_color; border-radius: 12px; }
.up-changelog-title { font-size: 16px; font-weight: 600; margin-bottom: 12px; }
.up-change { padding: 6px 0; font-size: 14px; }
.up-change-new { color: #34C759; }
.up-change-fix { color: #FF9F0A; }
.up-change-improve { color: @accent_bg_color; }
.up-version { margin: 16px; padding: 16px; background: @card_bg_color; border-radius: 12px; }
.up-version-label { font-size: 13px; opacity: 0.6; }
.up-version-value { font-size: 16px; font-weight: 600; margin-top: 2px; }
"

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "系统更新");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "up-window");

    GtkWidget *header = gtk_label_new("系统更新");
    gtk_widget_add_css_class(header, "up-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 状态 */
    GtkWidget *status = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(status, "up-status up-status-update");
    gtk_box_append(GTK_BOX(status), gtk_label_new("🔄"));
    GtkWidget *status_icon = gtk_widget_get_last_child(status);
    gtk_widget_add_css_class(status_icon, "up-status-icon");
    gtk_box_append(GTK_BOX(status), gtk_label_new("发现新版本"));
    GtkWidget *status_text = gtk_widget_get_last_child(status);
    gtk_widget_add_css_class(status_text, "up-status-text");
    gtk_box_append(GTK_BOX(status), gtk_label_new("WJZOS 0.1.4 可用 (当前 0.1.3)"));
    GtkWidget *status_detail = gtk_widget_get_last_child(status);
    gtk_widget_add_css_class(status_detail, "up-status-detail");
    gtk_box_append(GTK_BOX(vbox), status);

    /* 进度条 */
    GtkWidget *progress = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(progress, "up-progress");
    GtkWidget *fill = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(fill, "up-progress-fill");
    gtk_box_append(GTK_BOX(progress), fill);
    gtk_box_append(GTK_BOX(vbox), progress);

    /* 按钮 */
    GtkWidget *install = gtk_button_new_with_label("📥 下载并安装 (156 MB)");
    gtk_widget_add_css_class(install, "up-btn up-install-btn");
    gtk_box_append(GTK_BOX(vbox), install);

    /* 更新日志 */
    GtkWidget *changelog = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(changelog, "up-changelog");
    GtkWidget *cl_title = gtk_label_new("更新日志");
    gtk_widget_add_css_class(cl_title, "up-changelog-title");
    gtk_label_set_xalign(GTK_LABEL(cl_title), 0);
    gtk_box_append(GTK_BOX(changelog), cl_title);

    struct { const char *type; const char *text; } changes[] = {
        {"🆕", "新增: AI 助手支持 Function Calling"},
        {"🆕", "新增: 动态岛胶囊通知系统"},
        {"✨", "改进: 60fps 粒子启动动画"},
        {"✨", "改进: 蓝牙设备管理"},
        {"🐛", "修复: 电池显示不准确"},
        {"🐛", "修复: WiFi 断连问题"},
        {"🐛", "修复: 锁屏密码验证"},
    };
    for (int i = 0; i < 7; i++) {
        char change[256];
        snprintf(change, sizeof(change), "%s %s", changes[i].type, changes[i].text);
        GtkWidget *c = gtk_label_new(change);
        gtk_widget_add_css_class(c, "up-change");
        if (strstr(changes[i].type, "🆕")) gtk_widget_add_css_class(c, "up-change-new");
        else if (strstr(changes[i].type, "🐛")) gtk_widget_add_css_class(c, "up-change-fix");
        else gtk_widget_add_css_class(c, "up-change-improve");
        gtk_label_set_xalign(GTK_LABEL(c), 0);
        gtk_box_append(GTK_BOX(changelog), c);
    }
    gtk_box_append(GTK_BOX(vbox), changelog);

    /* 版本信息 */
    GtkWidget *version = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(version, "up-version");
    struct { const char *l; const char *v; } ver_items[] = {
        {"当前版本", "WJZOS 0.1.3"}, {"内核版本", "WJZKernel 0.1.3"},
        {"架构", "aarch64"}, {"安全补丁", "2026-07-01"},
    };
    for (int i = 0; i < 4; i++) {
        GtkWidget *label = gtk_label_new(ver_items[i].l);
        gtk_widget_add_css_class(label, "up-version-label");
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_box_append(GTK_BOX(version), label);
        GtkWidget *value = gtk_label_new(ver_items[i].v);
        gtk_widget_add_css_class(value, "up-version-value");
        gtk_label_set_xalign(GTK_LABEL(value), 0);
        gtk_box_append(GTK_BOX(version), value);
    }
    gtk_box_append(GTK_BOX(vbox), version);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
