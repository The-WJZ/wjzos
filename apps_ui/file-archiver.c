/*
 * file-archiver.c — WJZOS 归档器 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.fa-window { background: @theme_bg_color; }
.fa-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.fa-drop { margin: 16px; padding: 40px; border-radius: 16px; border: 2px dashed alpha(@borders, 0.3); text-align: center; }
.fa-drop:hover { border-color: @accent_bg_color; background: alpha(@accent_bg_color, 0.05); }
.fa-drop-icon { font-size: 48px; opacity: 0.3; margin-bottom: 8px; }
.fa-drop-text { font-size: 16px; opacity: 0.5; }
.fa-format { padding: 16px; }
.fa-format-title { font-size: 16px; font-weight: 600; padding: 0 16px 12px; }
.fa-format-btn { padding: 12px 20px; border-radius: 12px; font-size: 14px; margin: 4px; background: @card_bg_color; }
.fa-format-btn:checked { background: @accent_bg_color; color: @accent_fg_color; }
.fa-options { margin: 4px 16px; padding: 16px; background: @card_bg_color; border-radius: 12px; }
.fa-option-label { font-size: 14px; opacity: 0.7; }
.fa-action { margin: 16px; padding: 14px; border-radius: 12px; background: @accent_bg_color; color: @accent_fg_color; font-size: 16px; font-weight: 600; text-align: center; }
.fa-recent { padding: 16px; }
.fa-recent-title { font-size: 18px; font-weight: 600; padding: 0 16px 12px; }
.fa-recent-item { padding: 12px 16px; margin: 2px 16px; background: @card_bg_color; border-radius: 12px; }
.fa-recent-name { font-size: 14px; font-weight: 500; }
.fa-recent-info { font-size: 12px; opacity: 0.5; }
"

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "归档器");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "fa-window");

    GtkWidget *header = gtk_label_new("文件归档");
    gtk_widget_add_css_class(header, "fa-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 拖放区 */
    GtkWidget *drop = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(drop, "fa-drop");
    gtk_box_append(GTK_BOX(drop), gtk_label_new("📦"));
    GtkWidget *drop_icon = gtk_widget_get_last_child(drop);
    gtk_widget_add_css_class(drop_icon, "fa-drop-icon");
    gtk_box_append(GTK_BOX(drop), gtk_label_new("拖放文件到此处"));
    GtkWidget *drop_text = gtk_widget_get_last_child(drop);
    gtk_widget_add_css_class(drop_text, "fa-drop-text");
    gtk_box_append(GTK_BOX(vbox), drop);

    /* 格式选择 */
    GtkWidget *format_title = gtk_label_new("压缩格式");
    gtk_widget_add_css_class(format_title, "fa-format-title");
    gtk_label_set_xalign(GTK_LABEL(format_title), 0);
    gtk_box_append(GTK_BOX(vbox), format_title);

    GtkWidget *formats = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_halign(formats, GTK_ALIGN_CENTER);
    const char *fmts[] = {".zip", ".tar.gz", ".tar.xz", ".7z"};
    for (int i = 0; i < 4; i++) {
        GtkWidget *btn = gtk_toggle_button_new_with_label(fmts[i]);
        gtk_widget_add_css_class(btn, "fa-format-btn");
        if (i == 0) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), TRUE);
        gtk_box_append(GTK_BOX(formats), btn);
    }
    gtk_box_append(GTK_BOX(vbox), formats);

    /* 压缩级别 */
    GtkWidget *options = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(options, "fa-options");
    GtkWidget *level_label = gtk_label_new("压缩级别");
    gtk_widget_add_css_class(level_label, "fa-option-label");
    gtk_label_set_xalign(GTK_LABEL(level_label), 0);
    gtk_box_append(GTK_BOX(options), level_label);
    GtkWidget *scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 9, 1);
    gtk_range_set_value(GTK_RANGE(scale), 6);
    gtk_box_append(GTK_BOX(options), scale);
    gtk_box_append(GTK_BOX(vbox), options);

    /* 操作按钮 */
    GtkWidget *action = gtk_button_new_with_label("📦 创建归档");
    gtk_widget_add_css_class(action, "fa-action");
    gtk_box_append(GTK_BOX(vbox), action);

    /* 最近归档 */
    GtkWidget *recent_title = gtk_label_new("最近归档");
    gtk_widget_add_css_class(recent_title, "fa-recent-title");
    gtk_label_set_xalign(GTK_LABEL(recent_title), 0);
    gtk_box_append(GTK_BOX(vbox), recent_title);

    struct { const char *name; const char *info; } recent[] = {
        {"backup_2026-07-10.tar.gz", "2.3 GB · 今天 12:00"},
        {"photos.zip", "456 MB · 昨天 18:30"},
        {"project.7z", "89 MB · 周一 09:15"},
    };
    for (int i = 0; i < 3; i++) {
        GtkWidget *item = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_add_css_class(item, "fa-recent-item");
        gtk_box_append(GTK_BOX(item), gtk_label_new(recent[i].name));
        GtkWidget *name = gtk_widget_get_last_child(item);
        gtk_widget_add_css_class(name, "fa-recent-name");
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        GtkWidget *info = gtk_label_new(recent[i].info);
        gtk_widget_add_css_class(info, "fa-recent-info");
        gtk_label_set_xalign(GTK_LABEL(info), 0);
        gtk_box_append(GTK_BOX(item), info);
        gtk_box_append(GTK_BOX(vbox), item);
    }

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
