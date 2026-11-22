/*
 * network.c — WJZOS 网络 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.net-window { background: @theme_bg_color; }
.net-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.net-section { font-size: 13px; font-weight: 600; opacity: 0.5; padding: 20px 16px 6px; text-transform: uppercase; letter-spacing: 1px; }
.net-card { margin: 4px 16px; background: @card_bg_color; border-radius: 12px; overflow: hidden; }
.net-wifi-item { padding: 14px 16px; }
.net-wifi-item:hover { background: alpha(@accent_bg_color, 0.08); }
.net-wifi-icon { font-size: 20px; min-width: 32px; margin-right: 12px; }
.net-wifi-name { font-size: 16px; font-weight: 500; }
.net-wifi-signal { font-size: 12px; opacity: 0.5; }
.net-wifi-lock { font-size: 12px; opacity: 0.4; margin-left: 8px; }
.net-wifi-connected { color: @accent_bg_color; font-size: 12px; }
.net-toggle { padding: 14px 16px; }
.net-info-card { margin: 4px 16px; padding: 16px; background: @card_bg_color; border-radius: 12px; }
.net-info-label { font-size: 13px; opacity: 0.6; }
.net-info-value { font-size: 16px; font-weight: 500; margin-top: 2px; }
.net-speed { margin: 16px; padding: 20px; background: linear-gradient(135deg, #4facfe, #00f2fe); border-radius: 16px; text-align: center; color: white; }
.net-speed-label { font-size: 14px; opacity: 0.8; }
.net-speed-value { font-size: 36px; font-weight: 700; margin: 8px 0; }
.net-speed-unit { font-size: 14px; opacity: 0.7; }
"

typedef struct { const char *name; int signal; bool locked; bool connected; } WifiNetwork;

static WifiNetwork networks[] = {
    {"Home-5G", 95, true, true},
    {"Office-WiFi", 78, true, false},
    {"ChinaNet-Free", 45, false, false},
    {"Neighbor-AP", 32, true, false},
    {"Guest-Network", 20, false, false},
};

static const char *signal_icon(int strength) {
    if (strength >= 80) return "▂▄▆█";
    if (strength >= 60) return "▂▄▆░";
    if (strength >= 40) return "▂▄░░";
    if (strength >= 20) return "▂░░░";
    return "░░░░";
}

static GtkWidget *create_wifi_row(const WifiNetwork *w) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(row, "net-wifi-item");
    gtk_widget_set_valign(row, GTK_ALIGN_CENTER);

    GtkWidget *icon = gtk_label_new(w->connected ? "✅" : "📶");
    gtk_widget_add_css_class(icon, "net-wifi-icon");
    gtk_box_append(GTK_BOX(row), icon);

    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(info, TRUE);
    GtkWidget *name = gtk_label_new(w->name);
    gtk_widget_add_css_class(name, "net-wifi-name");
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_box_append(GTK_BOX(info), name);
    if (w->connected) {
        GtkWidget *status = gtk_label_new("已连接 · 192.168.1.100");
        gtk_widget_add_css_class(status, "net-wifi-connected");
        gtk_label_set_xalign(GTK_LABEL(status), 0);
        gtk_box_append(GTK_BOX(info), status);
    }
    gtk_box_append(GTK_BOX(row), info);

    char sig[32]; snprintf(sig, sizeof(sig), "%s %d%%", signal_icon(w->signal), w->signal);
    GtkWidget *signal = gtk_label_new(sig);
    gtk_widget_add_css_class(signal, "net-wifi-signal");
    gtk_box_append(GTK_BOX(row), signal);

    if (w->locked) {
        GtkWidget *lock = gtk_label_new("🔒");
        gtk_widget_add_css_class(lock, "net-wifi-lock");
        gtk_box_append(GTK_BOX(row), lock);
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
    gtk_window_set_title(GTK_WINDOW(win), "网络");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "net-window");

    /* 标题 */
    GtkWidget *header = gtk_label_new("网络");
    gtk_widget_add_css_class(header, "net-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    /* Wi-Fi 开关 */
    GtkWidget *toggle = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(toggle, "net-toggle");
    GtkWidget *toggle_label = gtk_label_new("Wi-Fi");
    gtk_widget_set_hexpand(toggle_label, TRUE);
    gtk_label_set_xalign(GTK_LABEL(toggle_label), 0);
    gtk_box_append(GTK_BOX(toggle), toggle_label);
    GtkWidget *sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(sw), TRUE);
    gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(toggle), sw);
    gtk_box_append(GTK_BOX(vbox), toggle);

    /* 网络速度 */
    GtkWidget *speed = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(speed, "net-speed");
    gtk_box_append(GTK_BOX(speed), gtk_label_new("当前网速"));
    GtkWidget *speed_val = gtk_label_new("12.5");
    gtk_widget_add_css_class(speed_val, "net-speed-value");
    gtk_box_append(GTK_BOX(speed), speed_val);
    gtk_box_append(GTK_BOX(speed), gtk_label_new("MB/s"));
    gtk_box_append(GTK_BOX(vbox), speed);

    /* 可用网络 */
    gtk_box_append(GTK_BOX(vbox), gtk_label_new("可用网络"));
    GtkWidget *s = gtk_widget_get_last_child(vbox);
    gtk_widget_add_css_class(s, "net-section");

    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(card, "net-card");
    for (int i = 0; i < 5; i++) {
        gtk_box_append(GTK_BOX(card), create_wifi_row(&networks[i]));
        if (i < 4) gtk_box_append(GTK_BOX(card), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    }
    gtk_box_append(GTK_BOX(vbox), card);

    /* 网络信息 */
    gtk_box_append(GTK_BOX(vbox), gtk_label_new("网络信息"));
    GtkWidget *s2 = gtk_widget_get_last_child(vbox);
    gtk_widget_add_css_class(s2, "net-section");

    GtkWidget *info_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(info_card, "net-info-card");
    struct { const char *label; const char *value; } info_items[] = {
        {"IP 地址", "192.168.1.100"}, {"子网掩码", "255.255.255.0"},
        {"网关", "192.168.1.1"}, {"DNS", "8.8.8.8, 8.8.4.4"},
        {"MAC 地址", "AA:BB:CC:DD:EE:FF"},
    };
    for (int i = 0; i < 5; i++) {
        GtkWidget *label = gtk_label_new(info_items[i].label);
        gtk_widget_add_css_class(label, "net-info-label");
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_box_append(GTK_BOX(info_card), label);
        GtkWidget *value = gtk_label_new(info_items[i].value);
        gtk_widget_add_css_class(value, "net-info-value");
        gtk_label_set_xalign(GTK_LABEL(value), 0);
        gtk_box_append(GTK_BOX(info_card), value);
    }
    gtk_box_append(GTK_BOX(vbox), info_card);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
