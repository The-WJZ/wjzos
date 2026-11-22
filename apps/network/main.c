/*
 * WJZOS 网络 — Wi-Fi 管理
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#include "../adw-compat.h"

#define APP_ID "com.thewjz.network"

typedef struct {
    GtkWidget *scan_btn;
    GtkWidget *power_sw;
    GtkWidget *list_box;
    GtkWidget *status_label;
    GtkWidget *ip_label;
    GtkWidget *spinner;
} NetApp;

static NetApp g_app = {0};

static void net_wifi_connect_cb(GtkButton *b, gpointer d) {
    GtkWidget **w = d;
    const char *s = g_object_get_data(G_OBJECT(w[0]), "ssid");
    const char *p = gtk_editable_get_text(GTK_EDITABLE(w[1]));
    svc_wifi_connect(s, p);
    wjz_log_net_connect(s);
    adw_dialog_close(ADW_DIALOG(gtk_widget_get_ancestor(GTK_WIDGET(b), ADW_TYPE_DIALOG)));
    g_free(w);
}

static void net_row_activated(AdwActionRow *r, gpointer ud) {
    const char *ssid = g_object_get_data(G_OBJECT(r), "ssid");
    bool secured = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(r), "secured"));

    if (secured) {
        GtkWidget *win = gtk_widget_get_ancestor(GTK_WIDGET(r), GTK_TYPE_WINDOW);
        AdwDialog *dlg = adw_dialog_new();
        adw_dialog_set_title(dlg, "连接 Wi-Fi");
        adw_dialog_set_content_width(dlg, 300);

        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
        gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
        gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);

        char *label_text = g_strdup_printf("连接到 \"%s\"", ssid);
        gtk_box_append(GTK_BOX(box), gtk_label_new(label_text));
        g_free(label_text);

        GtkWidget *entry = gtk_entry_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "密码");
        gtk_entry_set_visibility(GTK_ENTRY(entry), FALSE);
        gtk_box_append(GTK_BOX(box), entry);

        /* Store ssid + entry + r in an array for the button callback */
        GtkWidget **w = g_new(GtkWidget*, 3);
        w[0] = GTK_WIDGET(r);
        w[1] = entry;

        GtkWidget *btn = gtk_button_new_with_label("连接");
        gtk_widget_add_css_class(btn, "suggested-action");
        g_signal_connect(btn, "clicked", G_CALLBACK(net_wifi_connect_cb), w);
        gtk_box_append(GTK_BOX(box), btn);

        adw_dialog_set_child(dlg, box);
        adw_dialog_present(dlg, win);
        gtk_widget_grab_focus(entry);
    } else {
        svc_wifi_connect(ssid, NULL);
        wjz_log_net_connect(ssid);
    }
}

static void refresh_list(NetApp *app) {
    { GtkWidget *child;
      while ((child = gtk_widget_get_first_child(GTK_WIDGET(app->list_box))))
        gtk_list_box_remove(GTK_LIST_BOX(app->list_box), GTK_LIST_BOX_ROW(child)); }

    WifiNetwork nets[64];
    int n = svc_wifi_get_networks(nets, 64);

    if (n == 0) {
        GtkWidget *label = gtk_label_new("未发现网络\n点击扫描搜索 Wi-Fi");
        gtk_widget_add_css_class(label, "dim-label");
        gtk_widget_set_margin_top(label, 24);
        gtk_list_box_append(GTK_LIST_BOX(app->list_box), label);
        return;
    }

    for (int i = 0; i < n; i++) {
        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), nets[i].ssid);

        char *sub = g_strdup_printf("%s  信号: %d%%  %s",
            nets[i].bssid,
            (nets[i].rssi + 100) * 2,
            nets[i].secured ? "🔒" : "开放");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), sub);
        g_free(sub);

        const char *icon = nets[i].rssi > -50 ? "network-wireless-signal-excellent-symbolic" :
                          nets[i].rssi > -70 ? "network-wireless-signal-good-symbolic" :
                          "network-wireless-signal-weak-symbolic";
        adw_action_row_set_icon_name(ADW_ACTION_ROW(row), icon);
        adw_action_row_set_activatable(ADW_ACTION_ROW(row), TRUE);

        if (nets[i].connected) {
            GtkWidget *badge = gtk_label_new("✓");
            gtk_widget_add_css_class(badge, "success");
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), badge);
        }

        /* 点击连接 */
        char *ssid = g_strdup(nets[i].ssid);
        bool secured = nets[i].secured;
        g_object_set_data_full(G_OBJECT(row), "ssid", ssid, g_free);
        g_object_set_data(G_OBJECT(row), "secured", GINT_TO_POINTER(secured));

        g_signal_connect(row, "activated", G_CALLBACK(net_row_activated), NULL);

        gtk_list_box_append(GTK_LIST_BOX(app->list_box), row);
    }

    char status[64];
    snprintf(status, sizeof(status), "发现 %d 个网络", n);
    gtk_label_set_text(GTK_LABEL(app->status_label), status);
}

static void on_power_toggled(GtkSwitch *sw, gboolean state, gpointer data) {
    svc_wifi_power(state);
    wjz_log_setting_change("wifi", state ? "on" : "off");
    gtk_widget_set_sensitive(g_app.scan_btn, state);
    if (state) {
        gtk_label_set_text(GTK_LABEL(g_app.ip_label), "正在连接…");
    } else {
        gtk_label_set_text(GTK_LABEL(g_app.ip_label), "Wi-Fi 已关闭");
    }
}

static void on_scan_clicked(GtkButton *btn, gpointer data) {
    gtk_spinner_start(GTK_SPINNER(g_app.spinner));
    gtk_widget_set_visible(g_app.spinner, TRUE);
    gtk_label_set_text(GTK_LABEL(g_app.status_label), "扫描中…");

    { GtkWidget *child;
      while ((child = gtk_widget_get_first_child(GTK_WIDGET(g_app.list_box))))
        gtk_list_box_remove(GTK_LIST_BOX(g_app.list_box), GTK_LIST_BOX_ROW(child)); }

    svc_wifi_scan_start(NULL, NULL);
    refresh_list(&g_app);
    gtk_spinner_stop(GTK_SPINNER(g_app.spinner));
    gtk_widget_set_visible(g_app.spinner, FALSE);
}

static void activate(GtkApplication *application, gpointer data) {
    wjz_log_app_open("network");
    svc_wifi_init();

    GtkWidget *win = adw_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(win), "网络");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 600);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);

    /* Wi-Fi 开关 */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *label = gtk_label_new("Wi-Fi");
    gtk_widget_set_hexpand(label, TRUE);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_box_append(GTK_BOX(header), label);

    g_app.power_sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(g_app.power_sw), svc_wifi_is_powered());
    g_signal_connect(g_app.power_sw, "state-set", G_CALLBACK(on_power_toggled), NULL);
    gtk_box_append(GTK_BOX(header), g_app.power_sw);
    gtk_box_append(GTK_BOX(box), header);

    /* IP 地址 */
    g_app.ip_label = gtk_label_new(svc_wifi_is_connected() ?
        svc_wifi_get_ip() : "未连接");
    gtk_widget_add_css_class(g_app.ip_label, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(g_app.ip_label), 0);
    gtk_box_append(GTK_BOX(box), g_app.ip_label);

    /* 扫描 */
    GtkWidget *scan_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g_app.scan_btn = gtk_button_new_with_label("扫描网络");
    gtk_widget_add_css_class(g_app.scan_btn, "suggested-action");
    gtk_widget_set_hexpand(g_app.scan_btn, TRUE);
    gtk_widget_set_sensitive(g_app.scan_btn, svc_wifi_is_powered());
    g_signal_connect(g_app.scan_btn, "clicked", G_CALLBACK(on_scan_clicked), NULL);
    gtk_box_append(GTK_BOX(scan_box), g_app.scan_btn);

    g_app.spinner = gtk_spinner_new();
    gtk_widget_set_visible(g_app.spinner, FALSE);
    gtk_box_append(GTK_BOX(scan_box), g_app.spinner);
    gtk_box_append(GTK_BOX(box), scan_box);

    g_app.status_label = gtk_label_new("就绪");
    gtk_widget_add_css_class(g_app.status_label, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(g_app.status_label), 0);
    gtk_box_append(GTK_BOX(box), g_app.status_label);

    /* 网络列表 */
    g_app.list_box = gtk_list_box_new();
    gtk_widget_add_css_class(g_app.list_box, "boxed-list");
    gtk_widget_set_vexpand(g_app.list_box, TRUE);
    gtk_box_append(GTK_BOX(box), g_app.list_box);

    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
