/*
 * input-method.c — WJZOS 输入法 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.im-window { background: @theme_bg_color; }
.im-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.im-toggle { margin: 4px 16px; padding: 16px; background: @card_bg_color; border-radius: 12px; }
.im-section { font-size: 13px; font-weight: 600; opacity: 0.5; padding: 20px 16px 6px; text-transform: uppercase; letter-spacing: 1px; }
.im-lang { padding: 14px 16px; margin: 2px 16px; background: @card_bg_color; border-radius: 12px; }
.im-lang:hover { background: alpha(@accent_bg_color, 0.08); }
.im-lang-icon { font-size: 24px; min-width: 40px; margin-right: 12px; }
.im-lang-name { font-size: 16px; font-weight: 500; }
.im-lang-desc { font-size: 13px; opacity: 0.5; margin-top: 2px; }
.im-lang-active { border: 2px solid @accent_bg_color; }
.im-settings { margin: 16px; padding: 16px; background: @card_bg_color; border-radius: 12px; }
.im-setting-label { font-size: 14px; opacity: 0.7; margin-bottom: 4px; }
.im-preview { margin: 16px; padding: 20px; background: #1C1C1E; border-radius: 12px; min-height: 120px; }
.im-preview-text { font-size: 24px; color: white; line-height: 1.6; }
"

typedef struct { const char *icon; const char *name; const char *desc; bool active; } Language;

static Language languages[] = {
    {"⌨️", "拼音", "简体中文拼音输入", true},
    {"🔤", "英文", "英文键盘", false},
    {"🖊️", "手写", "手写识别输入", false},
    {"🗣️", "语音", "语音转文字输入", false},
    {"😊", "表情", "Emoji 表情输入", false},
    {"📝", "五笔", "五笔字型输入", false},
    {"🔡", "日语", "日语输入法", false},
    {"🇰🇷", "韩语", "韩语输入法", false},
};

static GtkWidget *create_lang_row(const Language *l) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(row, "im-lang");
    if (l->active) gtk_widget_add_css_class(row, "im-lang-active");
    gtk_widget_set_valign(row, GTK_ALIGN_CENTER);

    gtk_box_append(GTK_BOX(row), gtk_label_new(l->icon));
    GtkWidget *icon = gtk_widget_get_last_child(row);
    gtk_widget_add_css_class(icon, "im-lang-icon");

    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(info, TRUE);
    GtkWidget *name = gtk_label_new(l->name);
    gtk_widget_add_css_class(name, "im-lang-name");
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_box_append(GTK_BOX(info), name);
    GtkWidget *desc = gtk_label_new(l->desc);
    gtk_widget_add_css_class(desc, "im-lang-desc");
    gtk_label_set_xalign(GTK_LABEL(desc), 0);
    gtk_box_append(GTK_BOX(info), desc);
    gtk_box_append(GTK_BOX(row), info);

    if (l->active) {
        GtkWidget *check = gtk_label_new("✓");
        gtk_widget_set_opacity(check, 0.5);
        gtk_box_append(GTK_BOX(row), check);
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
    gtk_window_set_title(GTK_WINDOW(win), "输入法");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 640);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "im-window");

    GtkWidget *header = gtk_label_new("输入法");
    gtk_widget_add_css_class(header, "im-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 主开关 */
    GtkWidget *toggle = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(toggle, "im-toggle");
    GtkWidget *toggle_label = gtk_label_new("启用输入法");
    gtk_widget_set_hexpand(toggle_label, TRUE);
    gtk_label_set_xalign(GTK_LABEL(toggle_label), 0);
    gtk_box_append(GTK_BOX(toggle), toggle_label);
    GtkWidget *sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(sw), TRUE);
    gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(toggle), sw);
    gtk_box_append(GTK_BOX(vbox), toggle);

    /* 语言列表 */
    GtkWidget *section = gtk_label_new("输入语言");
    gtk_widget_add_css_class(section, "im-section");
    gtk_label_set_xalign(GTK_LABEL(section), 0);
    gtk_box_append(GTK_BOX(vbox), section);

    for (int i = 0; i < 8; i++)
        gtk_box_append(GTK_BOX(vbox), create_lang_row(&languages[i]));

    /* 键盘设置 */
    GtkWidget *settings_title = gtk_label_new("键盘设置");
    gtk_widget_add_css_class(settings_title, "im-section");
    gtk_label_set_xalign(GTK_LABEL(settings_title), 0);
    gtk_box_append(GTK_BOX(vbox), settings_title);

    GtkWidget *settings = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class(settings, "im-settings");

    struct { const char *label; double value; } settings_items[] = {
        {"按键音量", 0.5}, {"按键振动", 0.3}, {"长按延迟", 0.5},
    };
    for (int i = 0; i < 3; i++) {
        GtkWidget *label = gtk_label_new(settings_items[i].label);
        gtk_widget_add_css_class(label, "im-setting-label");
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_box_append(GTK_BOX(settings), label);
        GtkWidget *scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, 0.1);
        gtk_range_set_value(GTK_RANGE(scale), settings_items[i].value);
        gtk_box_append(GTK_BOX(settings), scale);
    }
    gtk_box_append(GTK_BOX(vbox), settings);

    /* 预览 */
    GtkWidget *preview_title = gtk_label_new("键盘预览");
    gtk_widget_add_css_class(preview_title, "im-section");
    gtk_label_set_xalign(GTK_LABEL(preview_title), 0);
    gtk_box_append(GTK_BOX(vbox), preview_title);

    GtkWidget *preview = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(preview, "im-preview");
    GtkWidget *preview_text = gtk_label_new("你好世界\nHello World");
    gtk_widget_add_css_class(preview_text, "im-preview-text");
    gtk_label_set_xalign(GTK_LABEL(preview_text), 0);
    gtk_box_append(GTK_BOX(preview), preview_text);
    gtk_box_append(GTK_BOX(vbox), preview);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
