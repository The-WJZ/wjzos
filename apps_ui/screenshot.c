/*
 * screenshot.c — WJZOS 截屏 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.ss-window { background: @theme_bg_color; }
.ss-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.ss-preview { margin: 16px; border-radius: 16px; min-height: 200px; background: #1C1C1E; }
.ss-controls { padding: 16px; }
.ss-mode-btn { padding: 12px 20px; border-radius: 12px; font-size: 14px; margin: 4px; background: @card_bg_color; }
.ss-mode-btn:checked { background: @accent_bg_color; color: @accent_fg_color; }
.ss-action-btn { padding: 14px; border-radius: 12px; font-size: 16px; font-weight: 600; margin: 4px 16px; }
.ss-capture-btn { background: @accent_bg_color; color: @accent_fg_color; }
.ss-record-btn { background: #FF3B30; color: white; }
.ss-history { padding: 16px; }
.ss-history-title { font-size: 18px; font-weight: 600; padding: 0 16px 12px; }
.ss-history-item { padding: 12px 16px; border-bottom: 1px solid alpha(@borders, 0.1); }
.ss-history-thumb { min-width: 64px; min-height: 40px; border-radius: 6px; background: #2C2C2E; margin-right: 12px; }
.ss-history-name { font-size: 14px; }
.ss-history-info { font-size: 12px; opacity: 0.5; }
"

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "截屏");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "ss-window");

    /* 标题 */
    GtkWidget *header = gtk_label_new("截屏与录屏");
    gtk_widget_add_css_class(header, "ss-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 预览区 */
    GtkWidget *preview = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(preview, "ss-preview");
    gtk_widget_set_halign(preview, GTK_ALIGN_CENTER);
    GtkWidget *preview_icon = gtk_label_new("📸");
    gtk_widget_set_opacity(preview_icon, 0.3);
    gtk_widget_set_valign(preview_icon, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(preview), preview_icon);
    gtk_box_append(GTK_BOX(vbox), preview);

    /* 模式选择 */
    GtkWidget *modes = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_halign(modes, GTK_ALIGN_CENTER);
    const char *mode_names[] = {"📱 全屏", "✂️ 区域", "🪟 窗口"};
    for (int i = 0; i < 3; i++) {
        GtkWidget *btn = gtk_toggle_button_new_with_label(mode_names[i]);
        gtk_widget_add_css_class(btn, "ss-mode-btn");
        if (i == 0) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), TRUE);
        gtk_box_append(GTK_BOX(modes), btn);
    }
    gtk_box_append(GTK_BOX(vbox), modes);

    /* 操作按钮 */
    GtkWidget *capture = gtk_button_new_with_label("📸 截屏");
    gtk_widget_add_css_class(capture, "ss-action-btn ss-capture-btn");
    gtk_box_append(GTK_BOX(vbox), capture);

    GtkWidget *record = gtk_button_new_with_label("🔴 开始录屏");
    gtk_widget_add_css_class(record, "ss-action-btn ss-record-btn");
    gtk_box_append(GTK_BOX(vbox), record);

    /* 历史记录 */
    GtkWidget *history_title = gtk_label_new("最近截屏");
    gtk_widget_add_css_class(history_title, "ss-history-title");
    gtk_label_set_xalign(GTK_LABEL(history_title), 0);
    gtk_box_append(GTK_BOX(vbox), history_title);

    struct { const char *name; const char *info; } history[] = {
        {"截屏 2026-07-10 12:30.png", "1920×1080 · 2.1 MB"},
        {"截屏 2026-07-10 10:15.png", "1920×1080 · 1.8 MB"},
        {"录屏 2026-07-09 15:00.mp4", "1920×1080 · 45 MB"},
    };
    for (int i = 0; i < 3; i++) {
        GtkWidget *item = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(item, "ss-history-item");
        gtk_widget_set_valign(item, GTK_ALIGN_CENTER);

        GtkWidget *thumb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(thumb, "ss-history-thumb");
        gtk_box_append(GTK_BOX(item), thumb);

        GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(info, TRUE);
        gtk_box_append(GTK_BOX(info), gtk_label_new(history[i].name));
        GtkWidget *desc = gtk_label_new(history[i].info);
        gtk_widget_add_css_class(desc, "ss-history-info");
        gtk_label_set_xalign(GTK_LABEL(desc), 0);
        gtk_box_append(GTK_BOX(info), desc);
        gtk_box_append(GTK_BOX(item), info);

        gtk_box_append(GTK_BOX(vbox), item);
    }

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
