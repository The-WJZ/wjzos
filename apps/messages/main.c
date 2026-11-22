/*
 * WJZOS 短信 — 短信收发
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#include "../adw-compat.h"

#define APP_ID "com.thewjz.messages"

static GtkWidget *conv_list;
static GtkWidget *chat_box;
static GtkWidget *chat_messages;
static GtkWidget *msg_entry;
static char current_number[32] = {0};

static void msg_back_clicked(GtkButton *b, gpointer d) {
    gtk_widget_set_visible(chat_box, FALSE);
    gtk_widget_set_visible(conv_list, TRUE);
}

static void msg_send_dialog_cb(GtkButton *b, gpointer d) {
    GtkWidget **w = d;
    const char *to = gtk_editable_get_text(GTK_EDITABLE(w[0]));
    const char *body = gtk_editable_get_text(GTK_EDITABLE(w[1]));
    if (*to && *body) {
        svc_sms_send(to, body);
        wjz_log_action(WJZ_CAT_NET, "sms_send", to);
        adw_dialog_close(ADW_DIALOG(gtk_widget_get_ancestor(GTK_WIDGET(b), ADW_TYPE_DIALOG)));
    }
}

static void add_message_bubble(const char *text, bool incoming, const char *time) {
    GtkWidget *bubble = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_halign(bubble, incoming ? GTK_ALIGN_START : GTK_ALIGN_END);
    gtk_widget_set_margin_top(bubble, 4);
    gtk_widget_set_margin_bottom(bubble, 4);

    GtkWidget *label = gtk_label_new(text);
    gtk_widget_add_css_class(label, "card");
    gtk_widget_set_margin_start(label, incoming ? 0 : 48);
    gtk_widget_set_margin_end(label, incoming ? 48 : 0);
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_box_append(GTK_BOX(bubble), label);

    GtkWidget *time_label = gtk_label_new(time);
    gtk_widget_add_css_class(time_label, "dim-label");
    gtk_widget_set_halign(time_label, incoming ? GTK_ALIGN_START : GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(bubble), time_label);

    gtk_box_append(GTK_BOX(chat_messages), bubble);
}

static void load_conversation(const char *number) {
    strncpy(current_number, number, 31);
    /* 清空 */
    { GtkWidget *child;
      while ((child = gtk_widget_get_first_child(GTK_WIDGET(chat_messages))))
        gtk_list_box_remove(GTK_LIST_BOX(chat_messages), GTK_LIST_BOX_ROW(child)); }

    gtk_widget_set_visible(conv_list, FALSE);
    gtk_widget_set_visible(chat_box, TRUE);

    SmsMessage msgs[100];
    int n = svc_sms_get_messages(msgs, 100, number);
    for (int i = 0; i < n; i++)
        add_message_bubble(msgs[i].body, msgs[i].incoming, msgs[i].timestamp);
}

static void on_send(GtkButton *btn, gpointer data) {
    const char *text = gtk_editable_get_text(GTK_EDITABLE(msg_entry));
    if (!*text || !current_number[0]) return;

    svc_sms_send(current_number, text);
    add_message_bubble(text, false, "刚刚");
    gtk_editable_set_text(GTK_EDITABLE(msg_entry), "");
    wjz_log_action(WJZ_CAT_NET, "sms_send", current_number);
}

static void on_new_message(GtkButton *btn, gpointer data) {
    GtkWidget *win = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_WINDOW);
    AdwDialog *dlg = adw_dialog_new();
    adw_dialog_set_title(dlg, "新短信");
    adw_dialog_set_content_width(dlg, 300);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);

    GtkWidget *to_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(to_entry), "收件人号码");
    gtk_entry_set_input_purpose(GTK_ENTRY(to_entry), GTK_INPUT_PURPOSE_PHONE);
    gtk_box_append(GTK_BOX(box), to_entry);

    GtkWidget *body_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(body_entry), "短信内容");
    gtk_box_append(GTK_BOX(box), body_entry);

    GtkWidget *send_btn = gtk_button_new_with_label("发送");
    gtk_widget_add_css_class(send_btn, "suggested-action");
    GtkWidget *send_widgets[2] = {to_entry, body_entry};
    g_signal_connect(send_btn, "clicked", G_CALLBACK(msg_send_dialog_cb), send_widgets);
    gtk_box_append(GTK_BOX(box), send_btn);

    adw_dialog_set_child(dlg, box);
    adw_dialog_present(dlg, win);
}

static void activate(GtkApplication *application, gpointer data) {
    wjz_log_app_open("messages");
    svc_sms_init();

    GtkWidget *win = adw_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(win), "短信");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 600);

    GtkWidget *main_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    /* 顶部 */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(header, 12);
    gtk_widget_set_margin_end(header, 12);
    gtk_widget_set_margin_top(header, 12);

    GtkWidget *title = gtk_label_new("短信");
    gtk_widget_set_hexpand(title, TRUE);
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_box_append(GTK_BOX(header), title);

    GtkWidget *new_btn = gtk_button_new_from_icon_name("mail-message-new-symbolic");
    g_signal_connect(new_btn, "clicked", G_CALLBACK(on_new_message), NULL);
    gtk_box_append(GTK_BOX(header), new_btn);
    gtk_box_append(GTK_BOX(main_box), header);

    /* 会话列表 */
    conv_list = gtk_list_box_new();
    gtk_widget_add_css_class(conv_list, "boxed-list");
    gtk_widget_set_margin_start(conv_list, 12);
    gtk_widget_set_margin_end(conv_list, 12);
    gtk_widget_set_vexpand(conv_list, TRUE);
    gtk_box_append(GTK_BOX(main_box), conv_list);

    /* 聊天界面 */
    chat_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_visible(chat_box, FALSE);
    gtk_widget_set_vexpand(chat_box, TRUE);

    GtkWidget *back_btn = gtk_button_new_with_label("返回");
    gtk_widget_set_margin_start(back_btn, 12);
    g_signal_connect(back_btn, "clicked", G_CALLBACK(msg_back_clicked), NULL);
    gtk_box_append(GTK_BOX(chat_box), back_btn);

    chat_messages = gtk_list_box_new();
    gtk_widget_set_vexpand(chat_messages, TRUE);
    gtk_box_append(GTK_BOX(chat_box), chat_messages);

    /* 输入框 */
    GtkWidget *input_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(input_box, 12);
    gtk_widget_set_margin_end(input_box, 12);
    gtk_widget_set_margin_bottom(input_box, 12);

    msg_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(msg_entry), "输入短信…");
    gtk_widget_set_hexpand(msg_entry, TRUE);
    gtk_box_append(GTK_BOX(input_box), msg_entry);

    GtkWidget *send_btn = gtk_button_new_from_icon_name("mail-send-symbolic");
    gtk_widget_add_css_class(send_btn, "suggested-action");
    g_signal_connect(send_btn, "clicked", G_CALLBACK(on_send), NULL);
    gtk_box_append(GTK_BOX(input_box), send_btn);

    gtk_box_append(GTK_BOX(chat_box), input_box);
    gtk_box_append(GTK_BOX(main_box), chat_box);

    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), main_box);
    gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
