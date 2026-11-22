/*
 * gallery.c — WJZOS 相册 (美化版)
 * 网格缩略图，照片/视频分类，幻灯片
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.gallery-window { background: #000; }
.gallery-header { padding: 12px 16px; background: alpha(#1C1C1E, 0.95); backdrop-filter: blur(20px); }
.gallery-title { font-size: 28px; font-weight: 700; color: white; }
.gallery-tabs { padding: 8px 16px; }
.gallery-tab { padding: 8px 16px; border-radius: 20px; font-size: 14px; border: none; background: transparent; color: alpha(white, 0.5); margin: 0 4px; }
.gallery-tab:checked { background: alpha(white, 0.15); color: white; }
.gallery-grid { padding: 2px; }
.gallery-thumb { min-width: 120px; min-height: 120px; border-radius: 2px; margin: 2px; background: #1C1C1E; }
.gallery-thumb:hover { opacity: 0.8; }
.gallery-section { font-size: 16px; font-weight: 600; color: white; padding: 16px 16px 8px; }
.gallery-empty { font-size: 48px; opacity: 0.3; margin: 80px 0; }
.gallery-empty-text { font-size: 16px; opacity: 0.4; color: white; }
.gallery-fab { min-width: 56px; min-height: 56px; border-radius: 28px; background: @accent_bg_color; color: @accent_fg_color; font-size: 24px; box-shadow: 0 4px 12px rgba(0,0,0,0.4); }
"

/* 模拟照片数据 */
typedef struct { const char *color; const char *label; bool is_video; } Photo;

static Photo photos[] = {
    {"#FF6B6B", "日落", false}, {"#4ECDC4", "海边", false}, {"#45B7D1", "天空", false},
    {"#96CEB4", "花园", false}, {"#FFEAA7", "阳光", false}, {"#DDA0DD", "晚霞", false},
    {"#98D8C8", "森林", false}, {"#F7DC6F", "沙滩", false}, {"#BB8FCE", "夜景", false},
    {"#85C1E9", "湖泊", false}, {"#F1948A", "花朵", false}, {"#82E0AA", "草地", false},
    {"#F8C471", "建筑", true},  {"#D7BDE2", "山脉", false}, {"#A3E4D7", "河流", true},
    {"#FAD7A0", "美食", false}, {"#AED6F1", "星空", false}, {"#D5F5E3", "雪景", false},
};

static GtkWidget *create_thumb(const Photo *p, int size) {
    GtkWidget *thumb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(thumb, "gallery-thumb");
    gtk_widget_set_size_request(thumb, size, size);

    char css[128];
    snprintf(css, sizeof(css), "background: %s; border-radius: 2px;", p->color);
    GtkCssProvider *prov = gtk_css_provider_new();
    gtk_css_provider_load_from_data(prov, css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(thumb),
        GTK_STYLE_PROVIDER(prov), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(prov);

    if (p->is_video) {
        GtkWidget *play = gtk_label_new("▶");
        gtk_widget_set_halign(play, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(play, GTK_ALIGN_CENTER);
        gtk_widget_set_opacity(play, 0.7);
        gtk_box_append(GTK_BOX(thumb), play);
    }

    return thumb;
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "相册");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 700);

    GtkWidget *overlay = gtk_overlay_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "gallery-window");

    /* 头部 */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(header, "gallery-header");
    GtkWidget *title = gtk_label_new("相册");
    gtk_widget_add_css_class(title, "gallery-title");
    gtk_widget_set_hexpand(title, TRUE);
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_box_append(GTK_BOX(header), title);
    GtkWidget *select_btn = gtk_button_new_with_label("选择");
    gtk_box_append(GTK_BOX(header), select_btn);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 标签页 */
    GtkWidget *tabs = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(tabs, "gallery-tabs");
    const char *tab_names[] = {"📷 照片", "🎬 视频", "❤️ 收藏", "📁 相簿"};
    for (int i = 0; i < 4; i++) {
        GtkWidget *btn = gtk_toggle_button_new_with_label(tab_names[i]);
        gtk_widget_add_css_class(btn, "gallery-tab");
        if (i == 0) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), TRUE);
        gtk_box_append(GTK_BOX(tabs), btn);
    }
    gtk_box_append(GTK_BOX(vbox), tabs);

    /* 照片网格 */
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *grid = gtk_flow_box_new();
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(grid), 3);
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(grid), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(grid, "gallery-grid");

    int n = sizeof(photos) / sizeof(photos[0]);
    for (int i = 0; i < n; i++) {
        gtk_flow_box_append(GTK_FLOW_BOX(grid), create_thumb(&photos[i], 128));
    }

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), grid);
    gtk_box_append(GTK_BOX(vbox), scroll);

    gtk_overlay_set_child(GTK_OVERLAY(overlay), vbox);

    /* 浮动按钮 */
    GtkWidget *fab = gtk_button_new_with_label("📷");
    gtk_widget_add_css_class(fab, "gallery-fab");
    gtk_widget_set_halign(fab, GTK_ALIGN_END);
    gtk_widget_set_valign(fab, GTK_ALIGN_END);
    gtk_widget_set_margin_end(fab, 20);
    gtk_widget_set_margin_bottom(fab, 20);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), fab);

    gtk_window_set_child(GTK_WINDOW(win), overlay);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
