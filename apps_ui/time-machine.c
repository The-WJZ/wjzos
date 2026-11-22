/*
 * time-machine.c — WJZOS 备份 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.tm-window { background: @theme_bg_color; }
.tm-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.tm-status { margin: 16px; padding: 20px; border-radius: 16px; text-align: center; }
.tm-status-ok { background: alpha(#34C759, 0.1); border: 1px solid alpha(#34C759, 0.3); }
.tm-status-warn { background: alpha(#FF9F0A, 0.1); border: 1px solid alpha(#FF9F0A, 0.3); }
.tm-status-icon { font-size: 48px; margin-bottom: 8px; }
.tm-status-text { font-size: 16px; font-weight: 600; }
.tm-status-detail { font-size: 13px; opacity: 0.6; margin-top: 4px; }
.tm-backup-btn { margin: 8px 16px; padding: 14px; border-radius: 12px; background: @accent_bg_color; color: @accent_fg_color; font-size: 16px; font-weight: 600; }
.tm-restore-btn { margin: 8px 16px; padding: 14px; border-radius: 12px; background: @card_bg_color; font-size: 16px; }
.tm-list { padding: 16px; }
.tm-list-title { font-size: 18px; font-weight: 600; padding: 0 16px 12px; }
.tm-item { padding: 14px 16px; margin: 2px 16px; background: @card_bg_color; border-radius: 12px; }
.tm-item-date { font-size: 16px; font-weight: 600; }
.tm-item-info { font-size: 13px; opacity: 0.6; margin-top: 2px; }
.tm-item-size { font-size: 13px; color: @accent_bg_color; }
"

typedef struct { const char *date; const char *info; const char *size; } Backup;

static Backup backups[] = {
    {"2026-07-10 12:00", "自动备份", "2.3 GB"},
    {"2026-07-09 12:00", "自动备份", "2.2 GB"},
    {"2026-07-08 18:30", "手动备份", "2.1 GB"},
    {"2026-07-01 12:00", "自动备份", "1.9 GB"},
};

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "备份");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "tm-window");

    GtkWidget *header = gtk_label_new("时间机器");
    gtk_widget_add_css_class(header, "tm-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 状态卡片 */
    GtkWidget *status = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(status, "tm-status tm-status-ok");
    gtk_box_append(GTK_BOX(status), gtk_label_new("✅"));
    GtkWidget *icon = gtk_widget_get_last_child(status);
    gtk_widget_add_css_class(icon, "tm-status-icon");
    gtk_box_append(GTK_BOX(status), gtk_label_new("备份正常"));
    GtkWidget *text = gtk_widget_get_last_child(status);
    gtk_widget_add_css_class(text, "tm-status-text");
    gtk_box_append(GTK_BOX(status), gtk_label_new("上次备份: 今天 12:00 · 下次: 明天 12:00"));
    GtkWidget *detail = gtk_widget_get_last_child(status);
    gtk_widget_add_css_class(detail, "tm-status-detail");
    gtk_box_append(GTK_BOX(vbox), status);

    /* 操作按钮 */
    GtkWidget *backup_btn = gtk_button_new_with_label("💾 立即备份");
    gtk_widget_add_css_class(backup_btn, "tm-backup-btn");
    gtk_box_append(GTK_BOX(vbox), backup_btn);

    GtkWidget *restore_btn = gtk_button_new_with_label("🔄 恢复数据");
    gtk_widget_add_css_class(restore_btn, "tm-restore-btn");
    gtk_box_append(GTK_BOX(vbox), restore_btn);

    /* 备份历史 */
    GtkWidget *list_title = gtk_label_new("备份历史");
    gtk_widget_add_css_class(list_title, "tm-list-title");
    gtk_label_set_xalign(GTK_LABEL(list_title), 0);
    gtk_box_append(GTK_BOX(vbox), list_title);

    for (int i = 0; i < 4; i++) {
        GtkWidget *item = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(item, "tm-item");
        gtk_widget_set_valign(item, GTK_ALIGN_CENTER);

        GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(info, TRUE);
        GtkWidget *date = gtk_label_new(backups[i].date);
        gtk_widget_add_css_class(date, "tm-item-date");
        gtk_label_set_xalign(GTK_LABEL(date), 0);
        gtk_box_append(GTK_BOX(info), date);
        GtkWidget *desc = gtk_label_new(backups[i].info);
        gtk_widget_add_css_class(desc, "tm-item-info");
        gtk_label_set_xalign(GTK_LABEL(desc), 0);
        gtk_box_append(GTK_BOX(info), desc);
        gtk_box_append(GTK_BOX(item), info);

        GtkWidget *size = gtk_label_new(backups[i].size);
        gtk_widget_add_css_class(size, "tm-item-size");
        gtk_widget_set_valign(size, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(item), size);

        gtk_box_append(GTK_BOX(vbox), item);
    }

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
