/*
 * WJZOS 电话 — 拨号与通话
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"

#define APP_ID "com.thewjz.phone"

static GtkWidget *dial_entry;
static GtkWidget *dial_btn;
static GtkWidget *status_label;
static GtkWidget *call_box;
static GtkWidget *number_label;
static GtkWidget *timer_label;
static bool in_call = false;
static guint timer_id = 0;
static int call_seconds = 0;

static void update_timer(void) {
    call_seconds++;
    int m = call_seconds / 60, s = call_seconds % 60;
    char buf[16]; snprintf(buf, sizeof(buf), "%02d:%02d", m, s);
    gtk_label_set_text(GTK_LABEL(timer_label), buf);
}

static gboolean phone_timer_cb(gpointer d) { update_timer(); return TRUE; }

static void on_call_state(CallState state, const char *number, void *data) {
    switch (state) {
        case CALL_INCOMING:
            gtk_label_set_text(GTK_LABEL(status_label), "来电…");
            gtk_label_set_text(GTK_LABEL(number_label), number);
            gtk_widget_set_visible(call_box, TRUE);
            break;
        case CALL_OUTGOING:
            gtk_label_set_text(GTK_LABEL(status_label), "呼叫中…");
            break;
        case CALL_ACTIVE:
            gtk_label_set_text(GTK_LABEL(status_label), "通话中");
            in_call = true;
            call_seconds = 0;
            timer_id = g_timeout_add(1000, (GSourceFunc)phone_timer_cb, NULL);
            break;
        case CALL_ENDED:
        case CALL_MISSED:
            gtk_label_set_text(GTK_LABEL(status_label), state == CALL_MISSED ? "未接来电" : "通话结束");
            in_call = false;
            if (timer_id) { g_source_remove(timer_id); timer_id = 0; }
            gtk_widget_set_visible(call_box, FALSE);
            break;
    }
}

static void on_digit_clicked(GtkButton *btn, gpointer data) {
    const char *digit = gtk_button_get_label(btn);
    const char *current = gtk_editable_get_text(GTK_EDITABLE(dial_entry));
    char new_text[32];
    snprintf(new_text, sizeof(new_text), "%s%s", current, digit);
    gtk_editable_set_text(GTK_EDITABLE(dial_entry), new_text);
}

static void on_call_clicked(GtkButton *btn, gpointer data) {
    const char *number = gtk_editable_get_text(GTK_EDITABLE(dial_entry));
    if (!*number) return;

    wjz_log_action(WJZ_CAT_NET, "call", number);
    svc_phone_dial(number);

    gtk_label_set_text(GTK_LABEL(number_label), number);
    gtk_widget_set_visible(call_box, TRUE);
    gtk_label_set_text(GTK_LABEL(status_label), "呼叫中…");
}

static void on_hangup_clicked(GtkButton *btn, gpointer data) {
    svc_phone_hangup();
    wjz_log_action(WJZ_CAT_NET, "hangup", "");
    in_call = false;
    if (timer_id) { g_source_remove(timer_id); timer_id = 0; }
    gtk_widget_set_visible(call_box, FALSE);
}

static void activate(GtkApplication *application, gpointer data) {
    wjz_log_app_open("phone");
    svc_phone_init();
    svc_phone_set_callback(on_call_state, NULL);

    GtkWidget *win = adw_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(win), "电话");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *main_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(main_box, 24);
    gtk_widget_set_margin_end(main_box, 24);
    gtk_widget_set_margin_top(main_box, 24);

    /* 通话中界面 */
    call_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_visible(call_box, FALSE);

    number_label = gtk_label_new("");
    gtk_widget_add_css_class(number_label, "title-1");
    gtk_box_append(GTK_BOX(call_box), number_label);

    status_label = gtk_label_new("呼叫中…");
    gtk_widget_add_css_class(status_label, "dim-label");
    gtk_box_append(GTK_BOX(call_box), status_label);

    timer_label = gtk_label_new("00:00");
    gtk_widget_add_css_class(timer_label, "title-2");
    gtk_box_append(GTK_BOX(call_box), timer_label);

    GtkWidget *hangup_btn = gtk_button_new();
    GtkWidget *hangup_icon = gtk_image_new_from_icon_name("call-stop-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(hangup_icon), 32);
    gtk_button_set_child(GTK_BUTTON(hangup_btn), hangup_icon);
    gtk_widget_add_css_class(hangup_btn, "destructive-action");
    gtk_widget_set_size_request(hangup_btn, 64, 64);
    g_signal_connect(hangup_btn, "clicked", G_CALLBACK(on_hangup_clicked), NULL);
    gtk_box_append(GTK_BOX(call_box), hangup_btn);

    gtk_box_append(GTK_BOX(main_box), call_box);

    /* 拨号界面 */
    GtkWidget *dial_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);

    dial_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(dial_entry), "输入号码");
    gtk_widget_add_css_class(dial_entry, "title-2");
    gtk_entry_set_alignment(GTK_ENTRY(dial_entry), 0.5);
    gtk_entry_set_input_purpose(GTK_ENTRY(dial_entry), GTK_INPUT_PURPOSE_PHONE);
    gtk_box_append(GTK_BOX(dial_box), dial_entry);

    /* 数字键盘 */
    GtkWidget *keypad = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(keypad), 8);
    gtk_grid_set_row_spacing(GTK_GRID(keypad), 8);
    gtk_widget_set_halign(keypad, GTK_ALIGN_CENTER);

    const char *digits[] = {"1","2","3","4","5","6","7","8","9","*","0","#"};
    for (int i = 0; i < 12; i++) {
        GtkWidget *btn = gtk_button_new_with_label(digits[i]);
        gtk_widget_set_size_request(btn, 72, 52);
        gtk_widget_add_css_class(btn, "circular");
        g_signal_connect(btn, "clicked", G_CALLBACK(on_digit_clicked), NULL);
        gtk_grid_attach(GTK_GRID(keypad), btn, i % 3, i / 3, 1, 1);
    }
    gtk_box_append(GTK_BOX(dial_box), keypad);

    /* 拨号按钮 */
    GtkWidget *call_btn = gtk_button_new();
    GtkWidget *call_icon = gtk_image_new_from_icon_name("call-start-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(call_icon), 32);
    gtk_button_set_child(GTK_BUTTON(call_btn), call_icon);
    gtk_widget_add_css_class(call_btn, "suggested-action");
    gtk_widget_set_size_request(call_btn, 64, 64);
    gtk_widget_set_halign(call_btn, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(call_btn, 12);
    g_signal_connect(call_btn, "clicked", G_CALLBACK(on_call_clicked), NULL);
    gtk_box_append(GTK_BOX(dial_box), call_btn);

    gtk_box_append(GTK_BOX(main_box), dial_box);

    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), main_box);
    gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
