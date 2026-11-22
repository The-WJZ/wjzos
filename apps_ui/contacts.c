/*
 * contacts.c — WJZOS 联系人 (美化版)
 * 字母索引，头像卡片，搜索
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.contacts-window { background: @theme_bg_color; }
.contacts-header { padding: 16px; }
.contacts-search { border-radius: 12px; min-height: 40px; margin: 0 16px 8px; }
.contacts-letter { font-size: 13px; font-weight: 700; color: @accent_bg_color; padding: 8px 16px 4px; }
.contacts-item { padding: 12px 16px; }
.contacts-item:hover { background: alpha(@accent_bg_color, 0.08); }
.contacts-avatar { min-width: 44px; min-height: 44px; border-radius: 22px; font-size: 22px; margin-right: 14px; }
.contacts-name { font-size: 16px; font-weight: 500; color: @theme_fg_color; }
.contacts-phone { font-size: 13px; opacity: 0.5; margin-top: 2px; }
.contacts-index { position: fixed; right: 4px; font-size: 11px; }
.contacts-index-btn { min-width: 20px; min-height: 20px; border-radius: 10px; font-size: 11px; padding: 0; margin: 1px; background: transparent; color: @accent_bg_color; }
.contacts-index-btn:hover { background: alpha(@accent_bg_color, 0.15); }
.contacts-add-btn { min-width: 56px; min-height: 56px; border-radius: 28px; background: @accent_bg_color; color: @accent_fg_color; font-size: 28px; box-shadow: 0 4px 12px alpha(@accent_bg_color, 0.4); }
"

typedef struct { const char *name; const char *phone; const char *avatar; char letter; } Contact;

static Contact contacts[] = {
    {"陈伟", "138****1234", "🧑", 'C'}, {"程龙", "139****5678", "👨", 'C'},
    {"邓超", "137****9012", "🧑", 'D'}, {"丁一", "136****3456", "👨", 'D'},
    {"方圆", "135****7890", "👩", 'F'}, {"冯刚", "134****2345", "🧑", 'F'},
    {"郭靖", "133****6789", "👨", 'G'}, {"黄蓉", "132****0123", "👩", 'G'},
    {"李白", "131****4567", "🧑", 'L'}, {"林黛玉", "130****8901", "👩", 'L'},
    {"马超", "129****2345", "👨", 'M'}, {"孟浩然", "128****6789", "🧑", 'M'},
    {"孙悟空", "127****0123", "🐒", 'S'}, {"苏轼", "126****4567", "🧑", 'S'},
    {"王维", "125****8901", "👨", 'W'}, {"吴用", "124****2345", "🧑", 'W'},
    {"张三", "123****6789", "👨", 'Z'}, {"赵云", "122****0123", "🧑", 'Z'},
};

static const char *avatar_bg[] = {
    "#FF6B6B", "#4ECDC4", "#45B7D1", "#96CEB4", "#FFEAA7",
    "#DDA0DD", "#98D8C8", "#F7DC6F", "#BB8FCE", "#85C1E9",
};

static GtkWidget *create_contact_row(const Contact *c) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(row, "contacts-item");
    gtk_widget_set_valign(row, GTK_ALIGN_CENTER);

    /* 头像 */
    GtkWidget *avatar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(avatar, "contacts-avatar");
    int bg_idx = (c->name[0] + c->name[1]) % 10;
    char css[128];
    snprintf(css, sizeof(css), "background-color: %s; color: white;", avatar_bg[bg_idx]);
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(avatar),
        GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
    GtkWidget *avatar_label = gtk_label_new(c->avatar);
    gtk_box_append(GTK_BOX(avatar), avatar_label);
    gtk_box_append(GTK_BOX(row), avatar);

    /* 信息 */
    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(info, TRUE);
    GtkWidget *name = gtk_label_new(c->name);
    gtk_widget_add_css_class(name, "contacts-name");
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_box_append(GTK_BOX(info), name);
    GtkWidget *phone = gtk_label_new(c->phone);
    gtk_widget_add_css_class(phone, "contacts-phone");
    gtk_label_set_xalign(GTK_LABEL(phone), 0);
    gtk_box_append(GTK_BOX(info), phone);
    gtk_box_append(GTK_BOX(row), info);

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
    gtk_window_set_title(GTK_WINDOW(win), "联系人");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 640);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "contacts-window");

    /* 标题 */
    GtkWidget *header = gtk_label_new("联系人");
    gtk_widget_add_css_class(header, "contacts-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_widget_set_margin_start(header, 16);
    gtk_widget_set_margin_top(header, 16);
    PangoAttrList *attrs = pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_size_new(28 * PANGO_SCALE));
    pango_attr_list_insert(attrs, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    gtk_label_set_attributes(GTK_LABEL(header), attrs);
    pango_attr_list_unref(attrs);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 搜索 */
    GtkWidget *search = gtk_search_entry_new();
    gtk_widget_add_css_class(search, "contacts-search");
    gtk_placeholder_text_set_text(gtk_search_entry_get_placeholder_entry(GTK_SEARCH_ENTRY(search)), "搜索联系人…");
    gtk_box_append(GTK_BOX(vbox), search);

    /* 联系人列表 */
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    char current_letter = 0;
    int n = sizeof(contacts) / sizeof(contacts[0]);
    for (int i = 0; i < n; i++) {
        if (contacts[i].letter != current_letter) {
            current_letter = contacts[i].letter;
            char letter_str[2] = {current_letter, '\0'};
            GtkWidget *letter = gtk_label_new(letter_str);
            gtk_widget_add_css_class(letter, "contacts-letter");
            gtk_label_set_xalign(GTK_LABEL(letter), 0);
            gtk_box_append(GTK_BOX(list), letter);
        }
        gtk_box_append(GTK_BOX(list), create_contact_row(&contacts[i]));
    }

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), list);
    gtk_box_append(GTK_BOX(vbox), scroll);

    /* 添加按钮 */
    GtkWidget *add_btn = gtk_button_new_with_label("+");
    gtk_widget_add_css_class(add_btn, "contacts-add-btn");
    gtk_widget_set_halign(add_btn, GTK_ALIGN_END);
    gtk_widget_set_valign(add_btn, GTK_ALIGN_END);
    gtk_widget_set_margin_end(add_btn, 20);
    gtk_widget_set_margin_bottom(add_btn, 20);
    /* 浮动按钮需要 overlay */
    GtkWidget *overlay = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(overlay), vbox);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), add_btn);
    gtk_window_set_child(GTK_WINDOW(win), overlay);

    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
