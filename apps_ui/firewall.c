/*
 * firewall.c — WJZOS 防火墙 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.fw-window { background: @theme_bg_color; }
.fw-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.fw-toggle { margin: 4px 16px; padding: 16px; background: @card_bg_color; border-radius: 12px; }
.fw-stats { margin: 16px; padding: 20px; background: @card_bg_color; border-radius: 16px; }
.fw-stat { text-align: center; }
.fw-stat-value { font-size: 28px; font-weight: 700; color: @accent_bg_color; }
.fw-stat-label { font-size: 12px; opacity: 0.6; margin-top: 4px; }
.fw-rules { padding: 16px; }
.fw-rules-title { font-size: 18px; font-weight: 600; padding: 0 16px 12px; }
.fw-rule { padding: 14px 16px; margin: 2px 16px; background: @card_bg_color; border-radius: 12px; }
.fw-rule-icon { font-size: 20px; margin-right: 12px; }
.fw-rule-name { font-size: 16px; font-weight: 500; }
.fw-rule-desc { font-size: 13px; opacity: 0.5; margin-top: 2px; }
.fw-rule-blocked { color: #FF3B30; }
.fw-rule-allowed { color: #34C759; }
.fw-add-rule { margin: 8px 16px; padding: 14px; border-radius: 12px; border: 2px dashed alpha(@borders, 0.3); text-align: center; color: @accent_bg_color; font-size: 16px; }
.fw-add-rule:hover { border-color: @accent_bg_color; background: alpha(@accent_bg_color, 0.05); }
"

typedef struct { const char *icon; const char *name; const char *desc; bool blocked; } Rule;

static Rule rules[] = {
    {"🌐", "Chrome", "允许 · 入站和出站", false},
    {"💬", "微信", "允许 · 仅出站", false},
    {"📡", "未知进程", "已阻止 · 入站尝试", true},
    {"🔧", "SSH", "允许 · 端口 22", false},
    {"📧", "邮件客户端", "允许 · 端口 993/587", false},
};

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "防火墙");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "fw-window");

    GtkWidget *header = gtk_label_new("防火墙");
    gtk_widget_add_css_class(header, "fw-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 开关 */
    GtkWidget *toggle = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(toggle, "fw-toggle");
    GtkWidget *toggle_label = gtk_label_new("防火墙");
    gtk_widget_set_hexpand(toggle_label, TRUE);
    gtk_label_set_xalign(GTK_LABEL(toggle_label), 0);
    gtk_box_append(GTK_BOX(toggle), toggle_label);
    GtkWidget *sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(sw), TRUE);
    gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(toggle), sw);
    gtk_box_append(GTK_BOX(vbox), toggle);

    /* 统计 */
    GtkWidget *stats = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(stats, "fw-stats");
    gtk_widget_set_homogeneous(stats, TRUE);
    struct { const char *value; const char *label; } stat_items[] = {
        {"1,234", "已阻止"}, {"5,678", "已允许"}, {"99.8%", "拦截率"},
    };
    for (int i = 0; i < 3; i++) {
        GtkWidget *stat = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_add_css_class(stat, "fw-stat");
        gtk_box_append(GTK_BOX(stat), gtk_label_new(stat_items[i].value));
        GtkWidget *val = gtk_widget_get_last_child(stat);
        gtk_widget_add_css_class(val, "fw-stat-value");
        gtk_box_append(GTK_BOX(stat), gtk_label_new(stat_items[i].label));
        GtkWidget *lab = gtk_widget_get_last_child(stat);
        gtk_widget_add_css_class(lab, "fw-stat-label");
        gtk_box_append(GTK_BOX(stats), stat);
    }
    gtk_box_append(GTK_BOX(vbox), stats);

    /* 规则列表 */
    GtkWidget *rules_title = gtk_label_new("应用规则");
    gtk_widget_add_css_class(rules_title, "fw-rules-title");
    gtk_label_set_xalign(GTK_LABEL(rules_title), 0);
    gtk_box_append(GTK_BOX(vbox), rules_title);

    for (int i = 0; i < 5; i++) {
        GtkWidget *rule = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_add_css_class(rule, "fw-rule");
        gtk_widget_set_valign(rule, GTK_ALIGN_CENTER);

        gtk_box_append(GTK_BOX(rule), gtk_label_new(rules[i].icon));
        GtkWidget *rule_icon = gtk_widget_get_last_child(rule);
        gtk_widget_add_css_class(rule_icon, "fw-rule-icon");

        GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(info, TRUE);
        GtkWidget *name = gtk_label_new(rules[i].name);
        gtk_widget_add_css_class(name, "fw-rule-name");
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_box_append(GTK_BOX(info), name);
        GtkWidget *desc = gtk_label_new(rules[i].desc);
        gtk_widget_add_css_class(desc, "fw-rule-desc");
        if (rules[i].blocked) gtk_widget_add_css_class(desc, "fw-rule-blocked");
        else gtk_widget_add_css_class(desc, "fw-rule-allowed");
        gtk_label_set_xalign(GTK_LABEL(desc), 0);
        gtk_box_append(GTK_BOX(info), desc);
        gtk_box_append(GTK_BOX(rule), info);

        gtk_box_append(GTK_BOX(vbox), rule);
    }

    /* 添加规则 */
    GtkWidget *add_rule = gtk_button_new_with_label("+ 添加规则");
    gtk_widget_add_css_class(add_rule, "fw-add-rule");
    gtk_box_append(GTK_BOX(vbox), add_rule);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
