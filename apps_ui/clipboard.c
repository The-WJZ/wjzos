/*
 * clipboard.c — WJZOS 剪贴板 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.clip-window { background: @theme_bg_color; }
.clip-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.clip-search { margin: 8px 16px 12px; border-radius: 12px; min-height: 40px; }
.clip-item { padding: 14px 16px; margin: 2px 16px; background: @card_bg_color; border-radius: 12px; }
.clip-item:hover { background: alpha(@accent_bg_color, 0.08); }
.clip-item-preview { font-size: 14px; line-height: 1.4; max-height: 60px; overflow: hidden; }
.clip-item-meta { font-size: 12px; opacity: 0.5; margin-top: 6px; }
.clip-item-type { font-size: 11px; padding: 2px 8px; border-radius: 6px; background: alpha(@accent_bg_color, 0.15); color: @accent_bg_color; }
.clip-item-actions { opacity: 0; }
.clip-item:hover .clip-item-actions { opacity: 1; }
.clip-clear { margin: 16px; padding: 14px; border-radius: 12px; background: alpha(#FF3B30, 0.1); color: #FF3B30; font-size: 16px; font-weight: 600; text-align: center; }
"

typedef struct { const char *preview; const char *type; const char *time; } ClipItem;

static ClipItem items[] = {
    {"Hello, World! 这是一段测试文本，用于展示剪贴板管理器的功能。", "文本", "刚刚"},
    {"https://github.com/openclaw/openclaw", "链接", "2 分钟前"},
    {"SELECT * FROM users WHERE id = 1;", "文本", "5 分钟前"},
    {"📸 截屏 2026-07-10 12:30.png", "图片", "10 分钟前"},
    {"const x = 42;\nconsole.log(x);", "代码", "15 分钟前"},
    {"192.168.1.100", "文本", "30 分钟前"},
    {"📁 /home/user/documents/report.pdf", "文件", "1 小时前"},
};

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "剪贴板");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "clip-window");

    GtkWidget *header = gtk_label_new("剪贴板");
    gtk_widget_add_css_class(header, "clip-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    GtkWidget *search = gtk_search_entry_new();
    gtk_widget_add_css_class(search, "clip-search");
    gtk_placeholder_text_set_text(gtk_search_entry_get_placeholder_entry(GTK_SEARCH_ENTRY(search)), "搜索剪贴板…");
    gtk_box_append(GTK_BOX(vbox), search);

    for (int i = 0; i < 7; i++) {
        GtkWidget *item = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_add_css_class(item, "clip-item");

        GtkWidget *preview = gtk_label_new(items[i].preview);
        gtk_widget_add_css_class(preview, "clip-item-preview");
        gtk_label_set_xalign(GTK_LABEL(preview), 0);
        gtk_label_set_wrap(GTK_LABEL(preview), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(preview), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_ellipsize(GTK_LABEL(preview), PANGO_ELLIPSIZE_END);
        gtk_label_set_lines(GTK_LABEL(preview), 3);
        gtk_box_append(GTK_BOX(item), preview);

        GtkWidget *meta = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_valign(meta, GTK_ALIGN_CENTER);
        GtkWidget *type = gtk_label_new(items[i].type);
        gtk_widget_add_css_class(type, "clip-item-type");
        gtk_box_append(GTK_BOX(meta), type);
        GtkWidget *time = gtk_label_new(items[i].time);
        gtk_widget_add_css_class(time, "clip-item-meta");
        gtk_box_append(GTK_BOX(meta), time);
        gtk_widget_set_hexpand(time, TRUE);
        gtk_label_set_xalign(GTK_LABEL(time), 1.0);
        GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_widget_add_css_class(actions, "clip-item-actions");
        GtkWidget *copy = gtk_button_new_from_icon_name("edit-copy-symbolic");
        gtk_widget_set_size_request(copy, 28, 28);
        gtk_box_append(GTK_BOX(actions), copy);
        GtkWidget *del = gtk_button_new_from_icon_name("edit-delete-symbolic");
        gtk_widget_set_size_request(del, 28, 28);
        gtk_box_append(GTK_BOX(actions), del);
        gtk_box_append(GTK_BOX(meta), actions);
        gtk_box_append(GTK_BOX(item), meta);

        gtk_box_append(GTK_BOX(vbox), item);
    }

    GtkWidget *clear = gtk_button_new_with_label("🗑️ 清空剪贴板");
    gtk_widget_add_css_class(clear, "clip-clear");
    gtk_box_append(GTK_BOX(vbox), clear);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
