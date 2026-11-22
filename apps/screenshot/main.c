#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#define APP_ID "com.thewjz.screenshot"
static GtkWidget *status_label;
static void on_fullscreen(GtkButton *btn, gpointer data) {
    const char *home = g_get_home_dir();
    char path[512]; time_t now = time(NULL);
    struct tm *tm = localtime(&now); char ts[32];
    strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", tm);
    snprintf(path, sizeof(path), "%s/Pictures/screenshot_%s.png", home ? home : "/tmp", ts);
    int rc = svc_screenshot_capture(path);
    char msg[512];
    if (rc == 0) { snprintf(msg, sizeof(msg), "✓ 已保存: %s", path); wjz_log_file_op("screenshot", path); }
    else snprintf(msg, sizeof(msg), "✗ 截屏失败");
    gtk_label_set_text(GTK_LABEL(status_label), msg);
}
static void on_record_toggle(GtkButton *btn, gpointer data) {
    if (svc_screenrecord_is_recording()) {
        svc_screenrecord_stop();
        gtk_button_set_label(btn, "开始录屏");
        gtk_widget_remove_css_class(btn, "destructive-action");
        gtk_widget_add_css_class(btn, "suggested-action");
        gtk_label_set_text(GTK_LABEL(status_label), "✓ 录屏已停止");
    } else {
        const char *home = g_get_home_dir();
        char path[512]; time_t now = time(NULL);
        struct tm *tm = localtime(&now); char ts[32];
        strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", tm);
        snprintf(path, sizeof(path), "%s/Videos/record_%s.mp4", home ? home : "/tmp", ts);
        svc_screenrecord_start(path, 30);
        gtk_button_set_label(btn, "停止录屏");
        gtk_widget_remove_css_class(btn, "suggested-action");
        gtk_widget_add_css_class(btn, "destructive-action");
        char msg[512]; snprintf(msg, sizeof(msg), "🔴 录屏中: %s", path);
        gtk_label_set_text(GTK_LABEL(status_label), msg);
        wjz_log_file_op("screenrecord", path);
    }
}
static void activate(GtkApplication *app, gpointer data) {
    wjz_log_app_open("screenshot");
    GtkWidget *win = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "截屏");
    gtk_window_set_default_size(GTK_WINDOW(win), 360, 400);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);
    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title), "<span size='x-large' weight='bold'>📸 截屏与录屏</span>");
    gtk_box_append(GTK_BOX(box), title);
    GtkWidget *ss_btn = gtk_button_new_with_label("截屏");
    gtk_widget_add_css_class(ss_btn, "suggested-action");
    gtk_widget_set_size_request(ss_btn, -1, 48);
    g_signal_connect(ss_btn, "clicked", G_CALLBACK(on_fullscreen), NULL);
    gtk_box_append(GTK_BOX(box), ss_btn);
    GtkWidget *rec_btn = gtk_button_new_with_label("开始录屏");
    gtk_widget_set_size_request(rec_btn, -1, 48);
    g_signal_connect(rec_btn, "clicked", G_CALLBACK(on_record_toggle), NULL);
    gtk_box_append(GTK_BOX(box), rec_btn);
    status_label = gtk_label_new("就绪");
    gtk_widget_add_css_class(status_label, "dim-label");
    gtk_box_append(GTK_BOX(box), status_label);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}
int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
