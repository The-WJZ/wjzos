/*
 * WJZOS 蓝牙 — 蓝牙设备管理
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#include "../adw-compat.h"

#define APP_ID "com.thewjz.bluetooth"

typedef struct {
    GtkWidget *scan_btn;
    GtkWidget *power_sw;
    GtkWidget *list_box;
    GtkWidget *status_label;
    GtkWidget *spinner;
    int device_count;
} BtApp;

static BtApp g_app = {0};

static void refresh_device_list(BtApp *app);

static gboolean bt_refresh_timeout(gpointer data) {
    refresh_device_list(data);
    return G_SOURCE_REMOVE;
}

static gboolean bt_scan_stop_timeout(gpointer d) {
    BtApp *a = d;
    svc_bt_scan_stop();
    gtk_spinner_stop(GTK_SPINNER(a->spinner));
    gtk_widget_set_visible(a->spinner, FALSE);
    refresh_device_list(a);
    return G_SOURCE_REMOVE;
}

static void bt_toggle_clicked(GtkButton *b, gpointer ud) {
    const char *address = g_object_get_data(G_OBJECT(b), "addr");
    GtkWidget *label = gtk_button_get_label(b);
    bool is_connected = g_strcmp0(label, "断开") == 0;
    if (is_connected) {
        svc_bt_disconnect(address);
        wjz_log_action(WJZ_CAT_SETTING, "bt_disconnect", address);
    } else {
        svc_bt_connect(address);
        wjz_log_action(WJZ_CAT_SETTING, "bt_connect", address);
    }
    g_timeout_add(500, bt_refresh_timeout, ud);
}

static void refresh_device_list(BtApp *app) {
    /* 清空列表 */
    { GtkWidget *child;
      while ((child = gtk_widget_get_first_child(GTK_WIDGET(app->list_box))))
        gtk_list_box_remove(GTK_LIST_BOX(app->list_box), GTK_LIST_BOX_ROW(child)); }

    BtDevice devices[32];
    int n = svc_bt_get_devices(devices, 32);

    if (n == 0) {
        GtkWidget *label = gtk_label_new("未发现设备\n点击扫描搜索附近设备");
        gtk_widget_add_css_class(label, "dim-label");
        gtk_widget_set_margin_top(label, 24);
        gtk_list_box_append(GTK_LIST_BOX(app->list_box), label);
        return;
    }

    for (int i = 0; i < n; i++) {
        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), devices[i].name);
        char *sub = g_strdup_printf("%s  %s  RSSI: %d",
            devices[i].address,
            devices[i].connected ? "已连接" : (devices[i].paired ? "已配对" : ""),
            devices[i].rssi);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), sub);
        g_free(sub);

        const char *icon = "bluetooth-symbolic";
        if (devices[i].type == 1) icon = "audio-headphones-symbolic";
        else if (devices[i].type == 2) icon = "input-keyboard-symbolic";
        else if (devices[i].type == 3) icon = "input-mouse-symbolic";
        adw_action_row_set_icon_name(ADW_ACTION_ROW(row), icon);
        adw_action_row_set_activatable(ADW_ACTION_ROW(row), TRUE);

        /* 连接/断开按钮 */
        GtkWidget *btn = gtk_button_new_with_label(devices[i].connected ? "断开" : "连接");
        gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);
        if (devices[i].connected)
            gtk_widget_add_css_class(btn, "destructive-action");
        else
            gtk_widget_add_css_class(btn, "suggested-action");

        char *addr = g_strdup(devices[i].address);
        g_object_set_data_full(G_OBJECT(btn), "addr", addr, g_free);
        g_signal_connect(btn, "clicked", G_CALLBACK(bt_toggle_clicked), app);

        adw_action_row_add_suffix(ADW_ACTION_ROW(row), btn);
        gtk_list_box_append(GTK_LIST_BOX(app->list_box), row);
    }

    char status[64];
    snprintf(status, sizeof(status), "发现 %d 个设备", n);
    gtk_label_set_text(GTK_LABEL(app->status_label), status);
}

static void on_scan_done(BtDevice *dev, void *userdata) {
    BtApp *app = userdata;
    app->device_count++;
    /* 添加到列表 */
    GtkWidget *row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), dev->name);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), dev->address);
    adw_action_row_set_icon_name(ADW_ACTION_ROW(row), "bluetooth-symbolic");
    gtk_list_box_append(GTK_LIST_BOX(app->list_box), row);
}

static void on_power_toggled(GtkSwitch *sw, gboolean state, gpointer data) {
    svc_bt_power(state);
    wjz_log_setting_change("bluetooth", state ? "on" : "off");
    gtk_widget_set_sensitive(GTK_WIDGET(g_app.scan_btn), state);
}

static void on_scan_clicked(GtkButton *btn, gpointer data) {
    BtApp *app = data;
    gtk_spinner_start(GTK_SPINNER(app->spinner));
    gtk_widget_set_visible(app->spinner, TRUE);
    gtk_label_set_text(GTK_LABEL(app->status_label), "扫描中…");

    /* 清空列表 */
    { GtkWidget *child;
      while ((child = gtk_widget_get_first_child(GTK_WIDGET(app->list_box))))
        gtk_list_box_remove(GTK_LIST_BOX(app->list_box), GTK_LIST_BOX_ROW(child)); }

    app->device_count = 0;
    svc_bt_scan_start(on_scan_done, app);

    /* 10秒后停止扫描 */
    g_timeout_add(10000, bt_scan_stop_timeout, app);
}

static void activate(GtkApplication *application, gpointer data) {
    wjz_log_app_open("bluetooth");
    svc_bt_init();

    GtkWidget *win = adw_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(win), "蓝牙");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 600);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);

    /* 顶部控制栏 */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);

    GtkWidget *power_label = gtk_label_new("蓝牙");
    gtk_widget_set_hexpand(power_label, TRUE);
    gtk_label_set_xalign(GTK_LABEL(power_label), 0);
    gtk_box_append(GTK_BOX(header), power_label);

    g_app.power_sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(g_app.power_sw), svc_bt_is_powered());
    g_signal_connect(g_app.power_sw, "state-set", G_CALLBACK(on_power_toggled), &g_app);
    gtk_box_append(GTK_BOX(header), g_app.power_sw);

    gtk_box_append(GTK_BOX(box), header);

    /* 扫描按钮 */
    GtkWidget *scan_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    g_app.scan_btn = gtk_button_new_with_label("扫描设备");
    gtk_widget_add_css_class(g_app.scan_btn, "suggested-action");
    gtk_widget_set_hexpand(g_app.scan_btn, TRUE);
    gtk_widget_set_sensitive(g_app.scan_btn, svc_bt_is_powered());
    g_signal_connect(g_app.scan_btn, "clicked", G_CALLBACK(on_scan_clicked), &g_app);
    gtk_box_append(GTK_BOX(scan_box), g_app.scan_btn);

    g_app.spinner = gtk_spinner_new();
    gtk_widget_set_visible(g_app.spinner, FALSE);
    gtk_box_append(GTK_BOX(scan_box), g_app.spinner);

    gtk_box_append(GTK_BOX(box), scan_box);

    /* 状态 */
    g_app.status_label = gtk_label_new("就绪");
    gtk_widget_add_css_class(g_app.status_label, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(g_app.status_label), 0);
    gtk_box_append(GTK_BOX(box), g_app.status_label);

    /* 设备列表 */
    g_app.list_box = gtk_list_box_new();
    gtk_widget_add_css_class(g_app.list_box, "boxed-list");
    gtk_widget_set_vexpand(g_app.list_box, TRUE);
    gtk_box_append(GTK_BOX(box), g_app.list_box);

    /* 初始提示 */
    GtkWidget *hint = gtk_label_new("开启蓝牙后点击扫描搜索附近设备");
    gtk_widget_add_css_class(hint, "dim-label");
    gtk_widget_set_margin_top(hint, 24);
    gtk_list_box_append(GTK_LIST_BOX(g_app.list_box), hint);

    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
