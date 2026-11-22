/*
 * browser.c — WJZOS 浏览器 (美化版)
 * 地址栏 + 标签页 + 书签栏
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.browser-window { background: @theme_bg_color; }
.browser-toolbar { padding: 6px 8px; background: @card_bg_color; border-bottom: 1px solid alpha(@borders, 0.2); }
.browser-url-bar { border-radius: 20px; min-height: 36px; padding: 0 16px; font-size: 14px; background: alpha(@borders, 0.15); }
.browser-url-bar:focus { background: alpha(@accent_bg_color, 0.1); border: 1px solid alpha(@accent_bg_color, 0.3); }
.browser-tabs { padding: 4px 8px; background: alpha(@card_bg_color, 0.5); }
.browser-tab { padding: 6px 12px; border-radius: 8px 8px 0 0; font-size: 12px; max-width: 180px; background: transparent; }
.browser-tab:checked { background: @theme_bg_color; }
.browser-tab-close { min-width: 16px; min-height: 16px; border-radius: 8px; padding: 0; font-size: 10px; background: transparent; opacity: 0.5; }
.browser-tab-close:hover { background: alpha(#FF3B30, 0.2); opacity: 1; }
.browser-bookmarks { padding: 4px 8px; }
.browser-bookmark { padding: 4px 10px; border-radius: 6px; font-size: 12px; background: transparent; color: @theme_fg_color; }
.browser-bookmark:hover { background: alpha(@accent_bg_color, 0.1); }
.browser-content { background: white; }
.browser-start { padding: 40px 20px; }
.browser-start-title { font-size: 32px; font-weight: 300; color: @theme_fg_color; margin-bottom: 24px; }
.browser-start-card { padding: 16px; border-radius: 12px; margin: 8px; min-width: 120px; background: @card_bg_color; }
.browser-start-card:hover { box-shadow: 0 2px 8px rgba(0,0,0,0.1); }
.browser-start-icon { font-size: 24px; margin-bottom: 8px; }
.browser-start-label { font-size: 13px; color: @theme_fg_color; }
.browser-nav-btn { min-width: 32px; min-height: 32px; border-radius: 16px; padding: 0; font-size: 16px; background: transparent; }
.browser-nav-btn:hover { background: alpha(@borders, 0.15); }
.browser-nav-btn:disabled { opacity: 0.3; }
"

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "浏览器");
    gtk_window_set_default_size(GTK_WINDOW(win), 900, 600);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "browser-window");

    /* 标签栏 */
    GtkWidget *tabs_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_add_css_class(tabs_bar, "browser-tabs");

    GtkWidget *tab1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_add_css_class(tab1, "browser-tab");
    gtk_box_append(GTK_BOX(tab1), gtk_label_new("🏠 新标签页"));
    GtkWidget *close1 = gtk_button_new_with_label("×");
    gtk_widget_add_css_class(close1, "browser-tab-close");
    gtk_box_append(GTK_BOX(tab1), close1);
    gtk_box_append(GTK_BOX(tabs_bar), tab1);

    GtkWidget *new_tab = gtk_button_new_with_label("+");
    gtk_widget_set_size_request(new_tab, 28, 28);
    gtk_box_append(GTK_BOX(tabs_bar), new_tab);
    gtk_box_append(GTK_BOX(vbox), tabs_bar);

    /* 工具栏 */
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(toolbar, "browser-toolbar");

    GtkWidget *back = gtk_button_new_with_label("‹");
    gtk_widget_add_css_class(back, "browser-nav-btn");
    gtk_widget_set_sensitive(back, FALSE);
    gtk_box_append(GTK_BOX(toolbar), back);

    GtkWidget *fwd = gtk_button_new_with_label("›");
    gtk_widget_add_css_class(fwd, "browser-nav-btn");
    gtk_widget_set_sensitive(fwd, FALSE);
    gtk_box_append(GTK_BOX(toolbar), fwd);

    GtkWidget *reload = gtk_button_new_with_label("↻");
    gtk_widget_add_css_class(reload, "browser-nav-btn");
    gtk_box_append(GTK_BOX(toolbar), reload);

    GtkWidget *url = gtk_entry_new();
    gtk_widget_add_css_class(url, "browser-url-bar");
    gtk_widget_set_hexpand(url, TRUE);
    gtk_placeholder_text_set_text(gtk_entry_get_placeholder_entry(GTK_ENTRY(url)), "搜索或输入网址");
    gtk_box_append(GTK_BOX(toolbar), url);

    GtkWidget *menu = gtk_button_new_with_label("⋮");
    gtk_widget_add_css_class(menu, "browser-nav-btn");
    gtk_box_append(GTK_BOX(toolbar), menu);
    gtk_box_append(GTK_BOX(vbox), toolbar);

    /* 书签栏 */
    GtkWidget *bookmarks = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(bookmarks, "browser-bookmarks");
    const char *sites[] = {"🏠 主页", "📧 邮件", "📺 视频", "🛒 购物", "📖 知乎", "🐙 GitHub"};
    for (int i = 0; i < 6; i++) {
        GtkWidget *btn = gtk_button_new_with_label(sites[i]);
        gtk_widget_add_css_class(btn, "browser-bookmark");
        gtk_box_append(GTK_BOX(bookmarks), btn);
    }
    gtk_box_append(GTK_BOX(vbox), bookmarks);

    /* 内容区 — 新标签页 */
    GtkWidget *start = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(start, "browser-start");
    gtk_widget_set_vexpand(start, TRUE);
    gtk_widget_set_halign(start, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(start, GTK_ALIGN_CENTER);

    GtkWidget *start_title = gtk_label_new("WJZOS 浏览器");
    gtk_widget_add_css_class(start_title, "browser-start-title");
    gtk_box_append(GTK_BOX(start), start_title);

    GtkWidget *quick_links = gtk_flow_box_new();
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(quick_links), 4);
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(quick_links), GTK_SELECTION_NONE);
    struct { const char *icon; const char *label; } links[] = {
        {"🔍", "搜索"}, {"📧", "邮件"}, {"📰", "新闻"}, {"🎮", "游戏"},
        {"📚", "学习"}, {"🎵", "音乐"}, {"🛒", "购物"}, {"💬", "社交"},
    };
    for (int i = 0; i < 8; i++) {
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_widget_add_css_class(card, "browser-start-card");
        gtk_widget_set_halign(card, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(card), gtk_label_new(links[i].icon));
        gtk_box_append(GTK_BOX(card), gtk_label_new(links[i].label));
        gtk_flow_box_append(GTK_FLOW_BOX(quick_links), card);
    }
    gtk_box_append(GTK_BOX(start), quick_links);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), start);
    gtk_box_append(GTK_BOX(vbox), scroll);

    gtk_window_set_child(GTK_WINDOW(win), vbox);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
