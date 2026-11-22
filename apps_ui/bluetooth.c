/*
 * bluetooth.c — WJZOS 蓝牙 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>
#include "wjzhal.h"

#define CSS "
.bt-window { background: @theme_bg_color; }
.bt-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.bt-toggle { padding: 12px 16px; margin: 4px 16px; background: @card_bg_color; border-radius: 12px; }
.bt-section { font-size: 13px; font-weight: 600; opacity: 0.5; padding: 20px 16px 6px; text-transform: uppercase; letter-spacing: 1px; }
.bt-device { padding: 14px 16px; margin: 2px 16px; background: @card_bg_color; border-radius: 12px; }
.bt-device:hover { background: alpha(@accent_bg_color, 0.08); }
.bt-device-icon { font-size: 28px; min-width: 44px; min-height: 44px; border-radius: 22px; margin-right: 14px; }
.bt-device-name { font-size: 16px; font-weight: 500; }
.bt-device-info { font-size: 13px; opacity: 0.5; margin-top: 2px; }
.bt-device-status { font-size: 12px; padding: 4px 10px; border-radius: 10px; }
.bt-connected { background: alpha(#34C759, 0.15); color: #34C759; }
.bt-paired { background: alpha(@accent_bg_color, 0.15); color: @accent_bg_color; }
.bt-scan-btn { padding: 12px; margin: 16px; border-radius: 12px; background: @accent_bg_color; color: @accent_fg_color; font-size: 16px; font-weight: 600; }
"

typedef struct { const char *icon; const char *name; const char *info; const char *status; const char *icon_bg; } BTDevice;

static BTDevice devices[] = {
    {"🎧", "AirPods Pro", "已连接 · 音频设备", "已连接", "#007AFF"},
    {"⌚", "Mi Band 8", "已配对 · 可穿戴", "已配对", "#FF9F0A"},
    {"🔊", "JBL Flip 6", "未配对 · 音频设备", "", "#FF3B30"},
    {"📱", "Galaxy S24", "未配对 · 手机", "", "#8E8E93"},
    {"🖥️", "Desktop-PC", "未配对 · 电脑", "", "#8E8E93"},
};

static GtkWidget *create_device_row(const BTDevice *d) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(row, "bt-device");
    gtk_widget_set_valign(row, GTK_ALIGN_CENTER);

    GtkWidget *icon_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(icon_box, "bt-device-icon");
    char css[128]; snprintf(css, sizeof(css), "background: alpha(%s, 0.15); color: %s;", d->icon_bg, d->icon_bg);
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(icon_box),
        GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
    gtk_box_append(GTK_BOX(icon_box), gtk_label_new(d->icon));
    gtk_box_append(GTK_BOX(row), icon_box);

    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(info, TRUE);
    GtkWidget *name = gtk_label_new(d->name);
    gtk_widget_add_css_class(name, "bt-device-name");
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_box_append(GTK_BOX(info), name);
    GtkWidget *desc = gtk_label_new(d->info);
    gtk_widget_add_css_class(desc, "bt-device-info");
    gtk_label_set_xalign(GTK_LABEL(desc), 0);
    gtk_box_append(GTK_BOX(info), desc);
    gtk_box_append(GTK_BOX(row), info);

    if (d->status[0]) {
        GtkWidget *status = gtk_label_new(d->status);
        gtk_widget_add_css_class(status, "bt-device-status");
        if (strstr(d->status, "连接")) gtk_widget_add_css_class(status, "bt-connected");
        else gtk_widget_add_css_class(status, "bt-paired");
        gtk_widget_set_valign(status, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(row), status);
    }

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
    gtk_window_set_title(GTK_WINDOW(win), "蓝牙");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "bt-window");

    gtk_box_append(GTK_BOX(vbox), gtk_label_new("蓝牙"));
    GtkWidget *header = gtk_widget_get_first_child(vbox);
    gtk_widget_add_css_class(header, "bt-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);

    /* 开关 */
    GtkWidget *toggle = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(toggle, "bt-toggle");
    GtkWidget *toggle_label = gtk_label_new("蓝牙");
    gtk_widget_set_hexpand(toggle_label, TRUE);
    gtk_label_set_xalign(GTK_LABEL(toggle_label), 0);
    gtk_box_append(GTK_BOX(toggle), toggle_label);
    GtkWidget *sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(sw), TRUE);
    gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(toggle), sw);
    gtk_box_append(GTK_BOX(vbox), toggle);

    /* 已连接 */
    gtk_box_append(GTK_BOX(vbox), gtk_label_new("已连接"));
    GtkWidget *s1 = gtk_widget_get_last_child(vbox);
    gtk_widget_add_css_class(s1, "bt-section");
    for (int i = 0; i < 2; i++) gtk_box_append(GTK_BOX(vbox), create_device_row(&devices[i]));

    /* 可用设备 */
    gtk_box_append(GTK_BOX(vbox), gtk_label_new("可用设备"));
    GtkWidget *s2 = gtk_widget_get_last_child(vbox);
    gtk_widget_add_css_class(s2, "bt-section");
    for (int i = 2; i < 5; i++) gtk_box_append(GTK_BOX(vbox), create_device_row(&devices[i]));

    /* 扫描按钮 */
    GtkWidget *scan = gtk_button_new_with_label("🔍 扫描设备");
    gtk_widget_add_css_class(scan, "bt-scan-btn");
    gtk_box_append(GTK_BOX(vbox), scan);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
