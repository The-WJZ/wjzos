/*
 * power.c — WJZOS 电源管理 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>
#include "wjzhal.h"

#define CSS "
.pw-window { background: @theme_bg_color; }
.pw-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.pw-battery-card { margin: 16px; padding: 24px; border-radius: 20px; text-align: center; }
.pw-battery-icon { font-size: 64px; margin-bottom: 8px; }
.pw-battery-pct { font-size: 56px; font-weight: 200; }
.pw-battery-status { font-size: 16px; opacity: 0.7; margin-top: 4px; }
.pw-battery-bar { margin: 16px 0; min-height: 8px; border-radius: 4px; background: alpha(@borders, 0.2); }
.pw-battery-fill { border-radius: 4px; min-height: 8px; }
.pw-info { margin: 4px 16px; padding: 16px; background: @card_bg_color; border-radius: 12px; }
.pw-info-row { padding: 6px 0; }
.pw-info-label { font-size: 14px; opacity: 0.6; }
.pw-info-value { font-size: 14px; font-weight: 600; }
.pw-mode { margin: 16px; }
.pw-mode-title { font-size: 16px; font-weight: 600; padding: 0 16px 12px; }
.pw-mode-card { padding: 14px 16px; margin: 2px 16px; background: @card_bg_color; border-radius: 12px; }
.pw-mode-icon { font-size: 24px; margin-right: 12px; }
.pw-mode-name { font-size: 16px; font-weight: 500; }
.pw-mode-desc { font-size: 13px; opacity: 0.5; margin-top: 2px; }
.pw-action { margin: 8px 16px; padding: 14px; border-radius: 12px; font-size: 16px; font-weight: 600; text-align: center; }
.pw-suspend { background: @card_bg_color; }
.pw-restart { background: alpha(#FF9F0A, 0.15); color: #FF9F0A; }
.pw-shutdown { background: alpha(#FF3B30, 0.15); color: #FF3B30; }
"

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "电源");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 640);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "pw-window");

    GtkWidget *header = gtk_label_new("电源管理");
    gtk_widget_add_css_class(header, "pw-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 电池卡片 */
    int pct = wjz_hal_battery_pct();
    bool charging = wjz_hal_battery_charging();
    if (pct < 0) pct = 78;

    GtkWidget *bat_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    char card_css[256];
    snprintf(card_css, sizeof(card_css),
        "background: linear-gradient(135deg, %s, %s);",
        pct > 20 ? "alpha(#34C759, 0.15)" : "alpha(#FF3B30, 0.15)",
        pct > 20 ? "alpha(#34C759, 0.05)" : "alpha(#FF3B30, 0.05)");
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, card_css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(bat_card),
        GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
    gtk_widget_add_css_class(bat_card, "pw-battery-card");

    gtk_box_append(GTK_BOX(bat_card), gtk_label_new(charging ? "⚡" : "🔋"));
    GtkWidget *bat_icon = gtk_widget_get_last_child(bat_card);
    gtk_widget_add_css_class(bat_icon, "pw-battery-icon");

    char pct_str[8]; snprintf(pct_str, sizeof(pct_str), "%d%%", pct);
    GtkWidget *pct_label = gtk_label_new(pct_str);
    gtk_widget_add_css_class(pct_label, "pw-battery-pct");
    gtk_box_append(GTK_BOX(bat_card), pct_label);

    GtkWidget *bat_status = gtk_label_new(charging ? "充电中 · 预计 1 小时充满" : "放电中 · 预计 5 小时");
    gtk_widget_add_css_class(bat_status, "pw-battery-status");
    gtk_box_append(GTK_BOX(bat_card), bat_status);

    /* 进度条 */
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(bar, "pw-battery-bar");
    GtkWidget *fill = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(fill, "pw-battery-fill");
    char fill_css[128];
    snprintf(fill_css, sizeof(fill_css), "min-width: %d%%; background: %s;", pct, pct > 20 ? "#34C759" : "#FF3B30");
    GtkCssProvider *fp = gtk_css_provider_new();
    gtk_css_provider_load_from_data(fp, fill_css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(fill),
        GTK_STYLE_PROVIDER(fp), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(fp);
    gtk_box_append(GTK_BOX(bar), fill);
    gtk_box_append(GTK_BOX(bat_card), bar);
    gtk_box_append(GTK_BOX(vbox), bat_card);

    /* 电池详情 */
    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(info, "pw-info");
    struct { const char *l; const char *v; } info_items[] = {
        {"健康度", "95%"}, {"循环次数", "328 次"}, {"设计容量", "4500 mAh"},
        {"当前容量", "4275 mAh"}, {"温度", "32°C"}, {"电压", "4.12V"},
    };
    for (int i = 0; i < 6; i++) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(row, "pw-info-row");
        GtkWidget *label = gtk_label_new(info_items[i].l);
        gtk_widget_add_css_class(label, "pw-info-label");
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_widget_set_hexpand(label, TRUE);
        gtk_box_append(GTK_BOX(row), label);
        GtkWidget *value = gtk_label_new(info_items[i].v);
        gtk_widget_add_css_class(value, "pw-info-value");
        gtk_label_set_xalign(GTK_LABEL(value), 1.0);
        gtk_box_append(GTK_BOX(row), value);
        gtk_box_append(GTK_BOX(info), row);
    }
    gtk_box_append(GTK_BOX(vbox), info);

    /* 省电模式 */
    GtkWidget *mode_title = gtk_label_new("省电模式");
    gtk_widget_add_css_class(mode_title, "pw-mode-title");
    gtk_label_set_xalign(GTK_LABEL(mode_title), 0);
    gtk_box_append(GTK_BOX(vbox), mode_title);

    struct { const char *icon; const char *name; const char *desc; } modes[] = {
        {"⚡", "高性能", "最大性能，耗电最快"},
        {"⚖️", "均衡", "性能和续航平衡"},
        {"🔋", "省电", "降低性能，延长续航"},
        {"🪫", "超级省电", "仅保留基本功能"},
    };
    for (int i = 0; i < 4; i++) {
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_add_css_class(card, "pw-mode-card");
        gtk_widget_set_valign(card, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(card), gtk_label_new(modes[i].icon));
        GtkWidget *mode_icon = gtk_widget_get_last_child(card);
        gtk_widget_add_css_class(mode_icon, "pw-mode-icon");
        GtkWidget *mode_info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(mode_info, TRUE);
        GtkWidget *name = gtk_label_new(modes[i].name);
        gtk_widget_add_css_class(name, "pw-mode-name");
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_box_append(GTK_BOX(mode_info), name);
        GtkWidget *desc = gtk_label_new(modes[i].desc);
        gtk_widget_add_css_class(desc, "pw-mode-desc");
        gtk_label_set_xalign(GTK_LABEL(desc), 0);
        gtk_box_append(GTK_BOX(mode_info), desc);
        gtk_box_append(GTK_BOX(card), mode_info);
        GtkWidget *sw = gtk_switch_new();
        gtk_switch_set_active(GTK_SWITCH(sw), i == 1);
        gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(card), sw);
        gtk_box_append(GTK_BOX(vbox), card);
    }

    /* 电源操作 */
    GtkWidget *suspend = gtk_button_new_with_label("💤 挂起");
    gtk_widget_add_css_class(suspend, "pw-action pw-suspend");
    gtk_box_append(GTK_BOX(vbox), suspend);

    GtkWidget *restart = gtk_button_new_with_label("🔄 重启");
    gtk_widget_add_css_class(restart, "pw-action pw-restart");
    gtk_box_append(GTK_BOX(vbox), restart);

    GtkWidget *shutdown = gtk_button_new_with_label("⏻ 关机");
    gtk_widget_add_css_class(shutdown, "pw-action pw-shutdown");
    gtk_box_append(GTK_BOX(vbox), shutdown);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
