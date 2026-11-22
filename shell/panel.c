/*
 * panel.c — 顶部状态栏 (改造版)
 * 原: fopen("/sys/class/power_supply/BAT0/capacity")
 * 改: wjz_hal_battery_pct()
 */
#include "panel.h"
#include "wjzhal.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <time.h>

struct _WjzPanel { GtkWidget parent; GtkWidget *time_label; GtkWidget *bat_label; guint tick_id; };
G_DEFINE_TYPE(WjzPanel, wjz_panel, GTK_TYPE_BOX)

static void update_time(WjzPanel *p) {
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    char buf[16];
    strftime(buf, sizeof(buf), "%H:%M", tm);
    gtk_label_set_text(GTK_LABEL(p->time_label), buf);
}

static void update_battery(WjzPanel *p) {
    int pct = wjz_hal_battery_pct();        /* 原: fopen("/sys/class/power_supply/BAT0/capacity") */
    bool ch = wjz_hal_battery_charging();    /* 原: fopen("/sys/class/power_supply/BAT0/status") */
    char buf[32];
    if (pct >= 0) snprintf(buf, sizeof(buf), "%s %d%%", ch ? "⚡" : "🔋", pct);
    else snprintf(buf, sizeof(buf), "🔋 --");
    gtk_label_set_text(GTK_LABEL(p->bat_label), buf);
}

static gboolean on_tick(gpointer d) {
    WjzPanel *p = d;
    update_time(p);
    update_battery(p);
    return G_SOURCE_CONTINUE;
}

static void wjz_panel_init(WjzPanel *p) {
    gtk_orientable_set_orientation(GTK_ORIENTABLE(p), GTK_ORIENTATION_HORIZONTAL);
    p->time_label = gtk_label_new("--:--");
    p->bat_label = gtk_label_new("🔋 --");
    gtk_box_append(GTK_BOX(p), p->time_label);
    gtk_box_append(GTK_BOX(p), gtk_label_new("  ")); /* 摄像头孔占位 */
    gtk_box_append(GTK_BOX(p), p->bat_label);
    gtk_widget_set_hexpand(p->time_label, TRUE);
    gtk_widget_set_halign(p->time_label, GTK_ALIGN_START);
    gtk_widget_set_halign(p->bat_label, GTK_ALIGN_END);
    on_tick(p);
    p->tick_id = g_timeout_add_seconds(10, on_tick, p);
}

static void wjz_panel_class_init(WjzPanelClass *c) { (void)c; }
WjzPanel *wjz_panel_new(const char *camera_position) {
    (void)camera_position;
    return g_object_new(WJZ_TYPE_PANEL, NULL);
}

void wjz_panel_set_camera_position(WjzPanel *self, const char *position) {
    (void)self;
    (void)position;
}
