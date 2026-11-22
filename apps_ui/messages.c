/*
 * messages.c — WJZOS 短信 (美化版)
 * 气泡对话框，iMessage 风格
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.msg-window { background: #000; }
.msg-header { padding: 12px 16px; background: alpha(#1C1C1E, 0.95); backdrop-filter: blur(20px); }
.msg-header-name { font-size: 16px; font-weight: 600; color: white; }
.msg-header-status { font-size: 12px; color: #34C759; }
.msg-list { padding: 8px 12px; }
.msg-bubble { padding: 10px 14px; border-radius: 18px; max-width: 260px; margin: 3px 0; font-size: 15px; line-height: 1.4; }
.msg-sent { background: #007AFF; color: white; margin-left: auto; border-bottom-right-radius: 4px; }
.msg-received { background: #2C2C2E; color: white; margin-right: auto; border-bottom-left-radius: 4px; }
.msg-time { font-size: 11px; color: alpha(white, 0.4); margin: 4px 8px; text-align: center; }
.msg-input-bar { padding: 8px 12px; background: alpha(#1C1C1E, 0.95); backdrop-filter: blur(20px); }
.msg-input { border-radius: 20px; min-height: 36px; padding: 8px 16px; font-size: 15px; background: #2C2C2E; color: white; border: none; }
.msg-send-btn { min-width: 36px; min-height: 36px; border-radius: 18px; background: #007AFF; color: white; border: none; font-size: 18px; }
.msg-send-btn:hover { background: #0A84FF; }
.msg-avatar { min-width: 40px; min-height: 40px; border-radius: 20px; background: #333; font-size: 20px; margin-right: 10px; }
"

typedef struct { const char *text; bool sent; const char *time; } Msg;

static Msg conversation[] = {
    {"你好！今天天气真好 ☀️", false, NULL},
    {"是啊，要不要出去走走？", true, NULL},
    {"好主意！去哪里？", false, NULL},
    {"公园怎么样？🌿", true, NULL},
    {"听起来不错！3 点见？", false, NULL},
    {"好的 👍", true, NULL},
};

static void add_bubble(GtkWidget *list, const char *text, bool sent) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    if (sent) gtk_widget_set_halign(box, GTK_ALIGN_END);
    else gtk_widget_set_halign(box, GTK_ALIGN_START);

    GtkWidget *bubble = gtk_label_new(text);
    gtk_widget_add_css_class(bubble, "msg-bubble");
    gtk_widget_add_css_class(bubble, sent ? "msg-sent" : "msg-received");
    gtk_label_set_wrap(GTK_LABEL(bubble), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(bubble), PANGO_WRAP_WORD_CHAR);
    gtk_box_append(GTK_BOX(box), bubble);
    gtk_box_append(GTK_BOX(list), box);
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "短信");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 640);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "msg-window");

    /* 头部 */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(header, "msg-header");

    GtkWidget *avatar = gtk_label_new("👤");
    gtk_widget_add_css_class(avatar, "msg-avatar");
    gtk_widget_set_valign(avatar, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(header), avatar);

    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *name = gtk_label_new("张三");
    gtk_widget_add_css_class(name, "msg-header-name");
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_box_append(GTK_BOX(info), name);
    GtkWidget *status = gtk_label_new("在线");
    gtk_widget_add_css_class(status, "msg-header-status");
    gtk_label_set_xalign(GTK_LABEL(status), 0);
    gtk_box_append(GTK_BOX(info), status);
    gtk_widget_set_hexpand(info, TRUE);
    gtk_box_append(GTK_BOX(header), info);

    GtkWidget *call_btn = gtk_button_new_from_icon_name("call-start-symbolic");
    gtk_box_append(GTK_BOX(header), call_btn);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 消息列表 */
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *msg_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(msg_list, "msg-list");

    add_bubble(msg_list, "今天 12:30", false);  /* 时间标签 */
    for (int i = 0; i < 6; i++)
        add_bubble(msg_list, conversation[i].text, conversation[i].sent);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), msg_list);
    gtk_box_append(GTK_BOX(vbox), scroll);

    /* 输入栏 */
    GtkWidget *input_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(input_bar, "msg-input-bar");

    GtkWidget *input = gtk_entry_new();
    gtk_widget_add_css_class(input, "msg-input");
    gtk_widget_set_hexpand(input, TRUE);
    gtk_placeholder_text_set_text(gtk_entry_get_placeholder_entry(GTK_ENTRY(input)), "输入消息…");
    gtk_box_append(GTK_BOX(input_bar), input);

    GtkWidget *send_btn = gtk_button_new_with_label("↑");
    gtk_widget_add_css_class(send_btn, "msg-send-btn");
    gtk_box_append(GTK_BOX(input_bar), send_btn);
    gtk_box_append(GTK_BOX(vbox), input_bar);

    gtk_window_set_child(GTK_WINDOW(win), vbox);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
