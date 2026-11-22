#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#include "../adw-compat.h"
#define APP_ID "com.thewjz.alarm"
static GtkWidget *list_box;
static GtkWidget *timer_label;
static GtkWidget *stopwatch_label;
static int sw_seconds = 0;
static guint sw_id = 0;
static bool sw_running = false;

static void alarm_save_cb(GtkButton *b, gpointer d);
static void sw_toggle_cb(GtkButton *b, gpointer d);
static gboolean sw_tick_cb(gpointer dd);

static void on_add_alarm(GtkButton *btn, gpointer data) {
    GtkWidget *win = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_WINDOW);
    AdwDialog *dlg = adw_dialog_new(); adw_dialog_set_title(dlg, "添加闹钟");
    adw_dialog_set_content_width(dlg, 300);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);
    GtkWidget *hour_spin = gtk_spin_button_new_with_range(0, 23, 1);
    GtkWidget *min_spin = gtk_spin_button_new_with_range(0, 59, 1);
    GtkWidget *time_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(time_box), gtk_label_new("时:"));
    gtk_box_append(GTK_BOX(time_box), hour_spin);
    gtk_box_append(GTK_BOX(time_box), gtk_label_new("分:"));
    gtk_box_append(GTK_BOX(time_box), min_spin);
    gtk_box_append(GTK_BOX(box), time_box);
    GtkWidget *save_btn = gtk_button_new_with_label("保存");
    gtk_widget_add_css_class(save_btn, "suggested-action");
    GtkWidget *alarm_widgets[2] = {hour_spin, min_spin};
    g_signal_connect(save_btn, "clicked", G_CALLBACK(alarm_save_cb), alarm_widgets);
    gtk_box_append(GTK_BOX(box), save_btn);
    adw_dialog_set_child(dlg, box); adw_dialog_present(dlg, win);
}

static void alarm_save_cb(GtkButton *b, gpointer d) {
    GtkWidget **w = d;
    int h = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w[0]));
    int m = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w[1]));
    char cmd[256]; snprintf(cmd, sizeof(cmd), "echo '闹钟提醒' | at %02d:%02d 2>/dev/null", h, m);
    system(cmd);
    char label[32]; snprintf(label, sizeof(label), "%02d:%02d", h, m);
    GtkWidget *row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), label);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), "已启用");
    gtk_list_box_append(GTK_LIST_BOX(list_box), row);
    wjz_log_action(WJZ_CAT_SETTING, "set_alarm", label);
    adw_dialog_close(ADW_DIALOG(gtk_widget_get_ancestor(GTK_WIDGET(b), ADW_TYPE_DIALOG)));
}

static gboolean sw_tick_cb(gpointer dd) {
    (void)dd;
    sw_seconds++;
    int m = sw_seconds/600, s = (sw_seconds/10)%60, cs = sw_seconds%10;
    char buf[16]; snprintf(buf, sizeof(buf), "%02d:%02d.%d", m, s, cs);
    gtk_label_set_text(GTK_LABEL(stopwatch_label), buf);
    return TRUE;
}

static void sw_toggle_cb(GtkButton *b, gpointer d) {
    (void)d;
    if (sw_running) {
        if (sw_id) g_source_remove(sw_id); sw_running = false;
        gtk_button_set_label(b, "开始");
    } else {
        sw_running = true; sw_seconds = 0;
        sw_id = g_timeout_add(100, sw_tick_cb, NULL);
        gtk_button_set_label(b, "停止");
    }
}

static void activate(GtkApplication *app, gpointer data) {
    wjz_log_app_open("alarm");
    GtkWidget *win = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "闹钟");
    gtk_window_set_default_size(GTK_WINDOW(win), 360, 500);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 16); gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);
    /* 闹钟列表 */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *title = gtk_label_new("⏰ 闹钟");
    gtk_widget_set_hexpand(title, TRUE); gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_box_append(GTK_BOX(header), title);
    GtkWidget *add_btn = gtk_button_new_from_icon_name("list-add-symbolic");
    g_signal_connect(add_btn, "clicked", G_CALLBACK(on_add_alarm), NULL);
    gtk_box_append(GTK_BOX(header), add_btn);
    gtk_box_append(GTK_BOX(box), header);
    list_box = gtk_list_box_new(); gtk_widget_add_css_class(list_box, "boxed-list");
    gtk_box_append(GTK_BOX(box), list_box);
    /* 秒表 */
    GtkWidget *sw_title = gtk_label_new("⏱ 秒表");
    gtk_label_set_xalign(GTK_LABEL(sw_title), 0);
    gtk_widget_set_margin_top(sw_title, 16);
    gtk_box_append(GTK_BOX(box), sw_title);
    stopwatch_label = gtk_label_new("00:00:00");
    gtk_widget_add_css_class(stopwatch_label, "title-1");
    gtk_box_append(GTK_BOX(box), stopwatch_label);
    GtkWidget *sw_btn = gtk_button_new_with_label("开始");
    g_signal_connect(sw_btn, "clicked", G_CALLBACK(sw_toggle_cb), NULL);
    gtk_box_append(GTK_BOX(box), sw_btn);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}
int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
