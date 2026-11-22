/*
 * store.c — WJZOS 应用商店 (美化版)
 * 精选推荐 + 分类浏览 + 搜索
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.store-window { background: @theme_bg_color; }
.store-header { padding: 20px 16px 8px; }
.store-title { font-size: 28px; font-weight: 700; }
.store-search { border-radius: 12px; min-height: 40px; margin: 8px 16px 16px; }
.store-featured { padding: 0 16px; }
.store-featured-card { border-radius: 16px; min-height: 180px; margin: 0 8px 16px; padding: 24px; }
.store-featured-title { font-size: 24px; font-weight: 700; color: white; }
.store-featured-desc { font-size: 14px; color: alpha(white, 0.8); margin-top: 8px; }
.store-featured-btn { margin-top: 12px; padding: 8px 20px; border-radius: 20px; background: alpha(white, 0.25); color: white; font-size: 14px; font-weight: 600; }
.store-section { padding: 16px 16px 8px; font-size: 20px; font-weight: 700; }
.store-categories { padding: 0 16px; }
.store-cat-card { padding: 16px; border-radius: 12px; min-width: 80px; text-align: center; margin: 4px; background: @card_bg_color; }
.store-cat-card:hover { box-shadow: 0 2px 8px rgba(0,0,0,0.1); }
.store-cat-icon { font-size: 28px; margin-bottom: 6px; }
.store-cat-name { font-size: 12px; color: @theme_fg_color; }
.store-app-list { padding: 0 16px; }
.store-app-item { padding: 12px 0; border-bottom: 1px solid alpha(@borders, 0.1); }
.store-app-icon { min-width: 56px; min-height: 56px; border-radius: 14px; font-size: 28px; margin-right: 14px; }
.store-app-name { font-size: 16px; font-weight: 600; }
.store-app-desc { font-size: 13px; opacity: 0.6; margin-top: 2px; }
.store-app-rating { font-size: 12px; opacity: 0.5; margin-top: 4px; }
.store-app-install { padding: 6px 16px; border-radius: 16px; background: @accent_bg_color; color: @accent_fg_color; font-size: 13px; font-weight: 600; min-width: 60px; }
.store-app-installed { padding: 6px 16px; border-radius: 16px; background: alpha(@borders, 0.15); font-size: 13px; opacity: 0.6; }
"

typedef struct { const char *icon; const char *name; const char *desc; const char *rating; const char *color; bool installed; } App;

static App featured_apps[] = {
    {"📝", "WJZOS 编辑器", "功能强大的代码编辑器", "4.8", "#4DCCE6", false},
    {"🧮", "超级计算器", "科学计算器，支持函数绘图", "4.6", "#E080FF", true},
    {"🌤️", "天气大师", "精准天气预报，全球覆盖", "4.7", "#7EB8FF", false},
};

static App all_apps[] = {
    {"📱", "微信", "社交通讯", "4.9", "#07C160", true},
    {"🎵", "网易云音乐", "音乐播放器", "4.7", "#FF3A3A", false},
    {"📺", "哔哩哔哩", "视频平台", "4.8", "#FB7299", true},
    {"🛒", "淘宝", "网上购物", "4.6", "#FF5000", false},
    {"🗺️", "高德地图", "导航出行", "4.7", "#3498DB", false},
    {"📖", "微信读书", "电子书阅读", "4.8", "#2BAF2B", false},
    {"🎮", "Steam", "游戏平台", "4.5", "#1B2838", false},
    {"💼", "钉钉", "办公协作", "4.4", "#4A90D9", true},
    {"📸", "美图秀秀", "图片编辑", "4.6", "#FF6B9D", false},
    {"🔐", "1Password", "密码管理", "4.9", "#3B69F5", false},
};

static GtkWidget *create_app_row(const App *app) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(row, "store-app-item");
    gtk_widget_set_valign(row, GTK_ALIGN_CENTER);

    /* 图标 */
    GtkWidget *icon_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(icon_box, "store-app-icon");
    char css[128];
    snprintf(css, sizeof(css), "background: %s; color: white;", app->color);
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(icon_box),
        GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
    gtk_box_append(GTK_BOX(icon_box), gtk_label_new(app->icon));
    gtk_box_append(GTK_BOX(row), icon_box);

    /* 信息 */
    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(info, TRUE);
    gtk_box_append(GTK_BOX(info), gtk_label_new(app->name));
    GtkWidget *desc = gtk_label_new(app->desc);
    gtk_widget_add_css_class(desc, "store-app-desc");
    gtk_label_set_xalign(GTK_LABEL(desc), 0);
    gtk_box_append(GTK_BOX(info), desc);
    char rating[32]; snprintf(rating, sizeof(rating), "⭐ %s", app->rating);
    GtkWidget *r = gtk_label_new(rating);
    gtk_widget_add_css_class(r, "store-app-rating");
    gtk_label_set_xalign(GTK_LABEL(r), 0);
    gtk_box_append(GTK_BOX(info), r);
    gtk_box_append(GTK_BOX(row), info);

    /* 安装按钮 */
    GtkWidget *btn;
    if (app->installed) {
        btn = gtk_button_new_with_label("已安装");
        gtk_widget_add_css_class(btn, "store-app-installed");
    } else {
        btn = gtk_button_new_with_label("获取");
        gtk_widget_add_css_class(btn, "store-app-install");
    }
    gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(row), btn);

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
    gtk_window_set_title(GTK_WINDOW(win), "商店");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 700);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "store-window");

    /* 标题 */
    GtkWidget *header = gtk_label_new("商店");
    gtk_widget_add_css_class(header, "store-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    PangoAttrList *attrs = pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_size_new(28 * PANGO_SCALE));
    pango_attr_list_insert(attrs, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    gtk_label_set_attributes(GTK_LABEL(header), attrs);
    pango_attr_list_unref(attrs);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 搜索 */
    GtkWidget *search = gtk_search_entry_new();
    gtk_widget_add_css_class(search, "store-search");
    gtk_placeholder_text_set_text(gtk_search_entry_get_placeholder_entry(GTK_SEARCH_ENTRY(search)), "搜索应用…");
    gtk_box_append(GTK_BOX(vbox), search);

    /* 精选 */
    GtkWidget *featured = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(featured, "store-featured");
    const char *gradients[] = {"linear-gradient(135deg, #667eea, #764ba2)", "linear-gradient(135deg, #f093fb, #f5576c)", "linear-gradient(135deg, #4facfe, #00f2fe)"};
    for (int i = 0; i < 3; i++) {
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_add_css_class(card, "store-featured-card");
        char css[256]; snprintf(css, sizeof(css), "background: %s;", gradients[i]);
        GtkCssProvider *p = gtk_css_provider_new();
        gtk_css_provider_load_from_data(p, css, -1);
        gtk_style_context_add_provider(gtk_widget_get_style_context(card),
            GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(p);
        gtk_box_append(GTK_BOX(card), gtk_label_new(featured_apps[i].name));
        GtkWidget *desc = gtk_label_new(featured_apps[i].desc);
        gtk_widget_add_css_class(desc, "store-featured-desc");
        gtk_box_append(GTK_BOX(card), desc);
        GtkWidget *btn = gtk_button_new_with_label("了解更多");
        gtk_widget_add_css_class(btn, "store-featured-btn");
        gtk_box_append(GTK_BOX(card), btn);
        gtk_box_append(GTK_BOX(featured), card);
    }
    gtk_box_append(GTK_BOX(vbox), featured);

    /* 分类 */
    gtk_box_append(GTK_BOX(vbox), gtk_label_new("分类"));
    GtkWidget *cats = gtk_flow_box_new();
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(cats), 4);
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(cats), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(cats, "store-categories");
    struct { const char *icon; const char *name; } categories[] = {
        {"🎮", "游戏"}, {"📱", "社交"}, {"🎵", "音乐"}, {"📸", "摄影"},
        {"💼", "办公"}, {"📚", "教育"}, {"🛒", "购物"}, {"🔧", "工具"},
    };
    for (int i = 0; i < 8; i++) {
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_add_css_class(card, "store-cat-card");
        gtk_widget_set_halign(card, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(card), gtk_label_new(categories[i].icon));
        gtk_box_append(GTK_BOX(card), gtk_label_new(categories[i].name));
        gtk_flow_box_append(GTK_FLOW_BOX(cats), card);
    }
    gtk_box_append(GTK_BOX(vbox), cats);

    /* 应用列表 */
    gtk_box_append(GTK_BOX(vbox), gtk_label_new("推荐应用"));
    for (int i = 0; i < 10; i++)
        gtk_box_append(GTK_BOX(vbox), create_app_row(&all_apps[i]));

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
