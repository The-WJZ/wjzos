/*
 * vpn.c — WJZOS VPN (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.vpn-window { background: @theme_bg_color; }
.vpn-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.vpn-status { margin: 16px; padding: 24px; border-radius: 16px; text-align: center; }
.vpn-status-off { background: alpha(#FF3B30, 0.08); border: 1px solid alpha(#FF3B30, 0.2); }
.vpn-status-on { background: alpha(#34C759, 0.08); border: 1px solid alpha(#34C759, 0.2); }
.vpn-status-icon { font-size: 48px; margin-bottom: 8px; }
.vpn-status-text { font-size: 20px; font-weight: 600; }
.vpn-status-detail { font-size: 13px; opacity: 0.6; margin-top: 4px; }
.vpn-toggle { margin: 8px 16px; padding: 14px; border-radius: 12px; background: @accent_bg_color; color: @accent_fg_color; font-size: 16px; font-weight: 600; text-align: center; }
.vpn-servers { padding: 16px; }
.vpn-servers-title { font-size: 18px; font-weight: 600; padding: 0 16px 12px; }
.vpn-server { padding: 14px 16px; margin: 2px 16px; background: @card_bg_color; border-radius: 12px; }
.vpn-server:hover { background: alpha(@accent_bg_color, 0.08); }
.vpn-server-flag { font-size: 24px; margin-right: 12px; }
.vpn-server-name { font-size: 16px; font-weight: 500; }
.vpn-server-ping { font-size: 12px; opacity: 0.5; }
.vpn-server-selected { border: 2px solid @accent_bg_color; }
"

typedef struct { const char *flag; const char *name; const char *ping; bool selected; } Server;

static Server servers[] = {
    {"🇯🇵", "日本东京", "45ms", true},
    {"🇺🇸", "美国洛杉矶", "180ms", false},
    {"🇬🇧", "英国伦敦", "220ms", false},
    {"🇩🇪", "德国法兰克福", "200ms", false},
    {"🇸🇬", "新加坡", "60ms", false},
    {"🇭🇰", "中国香港", "30ms", false},
};

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "VPN");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "vpn-window");

    GtkWidget *header = gtk_label_new("VPN");
    gtk_widget_add_css_class(header, "vpn-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 状态 */
    GtkWidget *status = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(status, "vpn-status vpn-status-off");
    gtk_box_append(GTK_BOX(status), gtk_label_new("🔒"));
    GtkWidget *status_icon = gtk_widget_get_last_child(status);
    gtk_widget_add_css_class(status_icon, "vpn-status-icon");
    gtk_box_append(GTK_BOX(status), gtk_label_new("VPN 已断开"));
    GtkWidget *status_text = gtk_widget_get_last_child(status);
    gtk_widget_add_css_class(status_text, "vpn-status-text");
    gtk_box_append(GTK_BOX(status), gtk_label_new("点击下方按钮连接"));
    GtkWidget *status_detail = gtk_widget_get_last_child(status);
    gtk_widget_add_css_class(status_detail, "vpn-status-detail");
    gtk_box_append(GTK_BOX(vbox), status);

    /* 连接按钮 */
    GtkWidget *toggle = gtk_button_new_with_label("🔗 连接 VPN");
    gtk_widget_add_css_class(toggle, "vpn-toggle");
    gtk_box_append(GTK_BOX(vbox), toggle);

    /* 服务器列表 */
    GtkWidget *servers_title = gtk_label_new("选择服务器");
    gtk_widget_add_css_class(servers_title, "vpn-servers-title");
    gtk_label_set_xalign(GTK_LABEL(servers_title), 0);
    gtk_box_append(GTK_BOX(vbox), servers_title);

    for (int i = 0; i < 6; i++) {
        GtkWidget *server = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_add_css_class(server, "vpn-server");
        if (servers[i].selected) gtk_widget_add_css_class(server, "vpn-server-selected");
        gtk_widget_set_valign(server, GTK_ALIGN_CENTER);

        gtk_box_append(GTK_BOX(server), gtk_label_new(servers[i].flag));
        GtkWidget *flag = gtk_widget_get_last_child(server);
        gtk_widget_add_css_class(flag, "vpn-server-flag");

        GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(info, TRUE);
        GtkWidget *name = gtk_label_new(servers[i].name);
        gtk_widget_add_css_class(name, "vpn-server-name");
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_box_append(GTK_BOX(info), name);
        GtkWidget *ping = gtk_label_new(servers[i].ping);
        gtk_widget_add_css_class(ping, "vpn-server-ping");
        gtk_label_set_xalign(GTK_LABEL(ping), 0);
        gtk_box_append(GTK_BOX(info), ping);
        gtk_box_append(GTK_BOX(server), info);

        if (servers[i].selected) {
            GtkWidget *check = gtk_label_new("✓");
            gtk_widget_set_opacity(check, 0.5);
            gtk_box_append(GTK_BOX(server), check);
        }

        gtk_box_append(GTK_BOX(vbox), server);
    }

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
