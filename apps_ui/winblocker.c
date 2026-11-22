/*
 * winblocker.c — WJZOS 窗口拦截器 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.wb-window { background: @theme_bg_color; }
.wb-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.wb-desc { font-size: 14px; opacity: 0.6; padding: 0 16px 16px; }
.wb-toggle { margin: 4px 16px; padding: 16px; background: @card_bg_color; border-radius: 12px; }
.wb-section { font-size: 13px; font-weight: 600; opacity: 0.5; padding: 20px 16px 6px; text-transform: uppercase; letter-spacing: 1px; }
.wb-rule { padding: 14px 16px; margin: 2px 16px; background: @card_bg_color; border-radius: 12px; }
.wb-rule:hover { background: alpha(@accent_bg_color, 0.08); }
.wb-rule-icon { font-size: 24px; min-width: 40px; margin-right: 12px; }
.wb-rule-name { font-size: 16px; font-weight: 500; }
.wb-rule-desc { font-size: 13px; opacity: 0.5; margin-top: 2px; }
.wb-add { margin: 8px 16px; padding: 14px; border-radius: 12px; border: 2px dashed alpha(@borders, 0.3); text-align: center; color: @accent_bg_color; font-size: 16px; }
.wb-add:hover { border-color: @accent_bg_color; background: alpha(@accent_bg_color, 0.05); }
"

typedef struct { const char *icon; const char *name; const char *desc; bool enabled; } BlockRule;

static BlockRule rules[] = {
    {"📢", "弹窗广告", "自动关闭弹窗广告窗口", true},
    {"📊", "追踪窗口", "阻止追踪和分析窗口", true},
    {"🔔", "通知弹窗", "在全屏时阻止通知弹窗", false},
    {"🪟", "自动更新", "阻止自动更新弹窗", true},
    {"📱", "推广窗口", "阻止应用内推广弹窗", true},
};

static GtkWidget *create_rule_row(const BlockRule *r) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(row, "wb-rule");
    gtk_widget_set_valign(row, GTK_ALIGN_CENTER);

    gtk_box_append(GTK_BOX(row), gtk_label_new(r->icon));
    GtkWidget *icon = gtk_widget_get_last_child(row);
    gtk_widget_add_css_class(icon, "wb-rule-icon");

    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(info, TRUE);
    GtkWidget *name = gtk_label_new(r->name);
    gtk_widget_add_css_class(name, "wb-rule-name");
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_box_append(GTK_BOX(info), name);
    GtkWidget *desc = gtk_label_new(r->desc);
    gtk_widget_add_css_class(desc, "wb-rule-desc");
    gtk_label_set_xalign(GTK_LABEL(desc), 0);
    gtk_box_append(GTK_BOX(info), desc);
    gtk_box_append(GTK_BOX(row), info);

    GtkWidget *sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(sw), r->enabled);
    gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(row), sw);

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
    gtk_window_set_title(GTK_WINDOW(win), "窗口拦截器");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "wb-window");

    GtkWidget *header = gtk_label_new("窗口拦截器");
    gtk_widget_add_css_class(header, "wb-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    GtkWidget *desc = gtk_label_new("自动拦截不需要的弹窗和广告窗口");
    gtk_widget_add_css_class(desc, "wb-desc");
    gtk_label_set_xalign(GTK_LABEL(desc), 0);
    gtk_label_set_wrap(GTK_LABEL(desc), TRUE);
    gtk_box_append(GTK_BOX(vbox), desc);

    /* 主开关 */
    GtkWidget *toggle = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(toggle, "wb-toggle");
    GtkWidget *toggle_label = gtk_label_new("启用窗口拦截");
    gtk_widget_set_hexpand(toggle_label, TRUE);
    gtk_label_set_xalign(GTK_LABEL(toggle_label), 0);
    gtk_box_append(GTK_BOX(toggle), toggle_label);
    GtkWidget *sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(sw), TRUE);
    gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(toggle), sw);
    gtk_box_append(GTK_BOX(vbox), toggle);

    /* 拦截规则 */
    GtkWidget *section = gtk_label_new("拦截规则");
    gtk_widget_add_css_class(section, "wb-section");
    gtk_label_set_xalign(GTK_LABEL(section), 0);
    gtk_box_append(GTK_BOX(vbox), section);

    for (int i = 0; i < 5; i++)
        gtk_box_append(GTK_BOX(vbox), create_rule_row(&rules[i]));

    /* 添加规则 */
    GtkWidget *add = gtk_button_new_with_label("+ 添加规则");
    gtk_widget_add_css_class(add, "wb-add");
    gtk_box_append(GTK_BOX(vbox), add);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
