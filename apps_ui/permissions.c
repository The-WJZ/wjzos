/*
 * permissions.c — WJZOS 权限管理 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.perm-window { background: @theme_bg_color; }
.perm-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.perm-section { font-size: 13px; font-weight: 600; opacity: 0.5; padding: 20px 16px 6px; text-transform: uppercase; letter-spacing: 1px; }
.perm-item { padding: 14px 16px; margin: 2px 16px; background: @card_bg_color; border-radius: 12px; }
.perm-item:hover { background: alpha(@accent_bg_color, 0.08); }
.perm-item-icon { font-size: 24px; min-width: 40px; margin-right: 12px; }
.perm-item-name { font-size: 16px; font-weight: 500; }
.perm-item-desc { font-size: 13px; opacity: 0.5; margin-top: 2px; }
.perm-item-count { font-size: 12px; padding: 4px 10px; border-radius: 10px; background: alpha(@accent_bg_color, 0.15); color: @accent_bg_color; }
"

typedef struct { const char *icon; const char *name; const char *desc; int count; } PermCategory;

static PermCategory categories[] = {
    {"📷", "相机", "管理应用相机访问权限", 5},
    {"🎤", "麦克风", "管理应用录音权限", 4},
    {"📍", "位置", "管理应用定位权限", 8},
    {"📁", "存储", "管理应用文件访问权限", 12},
    {"👤", "通讯录", "管理应用联系人访问权限", 3},
    {"📞", "电话", "管理应用拨号权限", 2},
    {"📱", "短信", "管理应用短信权限", 2},
    {"🔵", "蓝牙", "管理应用蓝牙权限", 4},
    {"🌐", "网络", "管理应用网络访问权限", 15},
    {"🔔", "通知", "管理应用通知权限", 10},
    {"🔐", "生物识别", "管理应用指纹/面部识别权限", 2},
    {"📋", "剪贴板", "管理应用剪贴板访问权限", 6},
};

static GtkWidget *create_perm_row(const PermCategory *p) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(row, "perm-item");
    gtk_widget_set_valign(row, GTK_ALIGN_CENTER);

    gtk_box_append(GTK_BOX(row), gtk_label_new(p->icon));
    GtkWidget *icon = gtk_widget_get_last_child(row);
    gtk_widget_add_css_class(icon, "perm-item-icon");

    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(info, TRUE);
    GtkWidget *name = gtk_label_new(p->name);
    gtk_widget_add_css_class(name, "perm-item-name");
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_box_append(GTK_BOX(info), name);
    GtkWidget *desc = gtk_label_new(p->desc);
    gtk_widget_add_css_class(desc, "perm-item-desc");
    gtk_label_set_xalign(GTK_LABEL(desc), 0);
    gtk_box_append(GTK_BOX(info), desc);
    gtk_box_append(GTK_BOX(row), info);

    char count_str[16]; snprintf(count_str, sizeof(count_str), "%d 个应用", p->count);
    GtkWidget *count = gtk_label_new(count_str);
    gtk_widget_add_css_class(count, "perm-item-count");
    gtk_widget_set_valign(count, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(row), count);

    return row;
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "权限管理");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "perm-window");

    GtkWidget *header = gtk_label_new("权限管理");
    gtk_widget_add_css_class(header, "perm-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    for (int i = 0; i < 12; i++)
        gtk_box_append(GTK_BOX(vbox), create_perm_row(&categories[i]));

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
