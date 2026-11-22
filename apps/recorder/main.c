#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#define APP_ID "com.thewjz.recorder"
static GtkWidget *status_label;
static GtkWidget *timer_label;
static GtkWidget *rec_btn;
static bool recording = false;
static GPid record_pid = 0;
static guint timer_id = 0;
static int seconds = 0;
static void update_timer(void) {
    seconds++;
    int m = seconds/60, s = seconds%60;
    char buf[16]; snprintf(buf, sizeof(buf), "%02d:%02d", m, s);
    gtk_label_set_text(GTK_LABEL(timer_label), buf);
}
static gboolean recorder_timer_cb(gpointer d) { update_timer(); return TRUE; }
static void on_record(GtkButton *btn, gpointer data) {
    if (recording) {
        if (record_pid) { kill(record_pid, SIGTERM); record_pid = 0; }
        recording = false;
        if (timer_id) { g_source_remove(timer_id); timer_id = 0; }
        gtk_button_set_label(btn, "开始录音");
        gtk_widget_remove_css_class(btn, "destructive-action");
        gtk_widget_add_css_class(btn, "suggested-action");
        gtk_label_set_text(GTK_LABEL(status_label), "✓ 录音已保存");
        gtk_label_set_text(GTK_LABEL(timer_label), "");
        wjz_log_action(WJZ_CAT_APP, "stop_recording", "");
    } else {
        const char *home = g_get_home_dir();
        char path[512]; time_t now = time(NULL);
        struct tm *tm = localtime(&now); char ts[32];
        strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", tm);
        snprintf(path, sizeof(path), "%s/Music/record_%s.wav", home ? home : "/tmp", ts);
        char cmd[512]; snprintf(cmd, sizeof(cmd), "arecord -f cd '%s' &", path);
        system(cmd);
        recording = true; seconds = 0;
        timer_id = g_timeout_add(1000, recorder_timer_cb, NULL);
        gtk_button_set_label(btn, "停止录音");
        gtk_widget_remove_css_class(btn, "suggested-action");
        gtk_widget_add_css_class(btn, "destructive-action");
        gtk_label_set_text(GTK_LABEL(status_label), "🔴 录音中…");
        wjz_log_action(WJZ_CAT_APP, "start_recording", path);
    }
}
static void activate(GtkApplication *app, gpointer data) {
    wjz_log_app_open("recorder");
    const char *home = g_get_home_dir();
    char dir[256]; snprintf(dir, sizeof(dir), "%s/Music", home ? home : "/tmp");
    mkdir(dir, 0755);
    GtkWidget *win = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "录音机");
    gtk_window_set_default_size(GTK_WINDOW(win), 360, 400);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 24);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 48);
    GtkWidget *icon = gtk_image_new_from_icon_name("audio-input-microphone-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 64);
    gtk_box_append(GTK_BOX(box), icon);
    timer_label = gtk_label_new("00:00");
    gtk_widget_add_css_class(timer_label, "title-1");
    gtk_box_append(GTK_BOX(box), timer_label);
    rec_btn = gtk_button_new_with_label("开始录音");
    gtk_widget_add_css_class(rec_btn, "suggested-action");
    gtk_widget_set_size_request(rec_btn, -1, 56);
    g_signal_connect(rec_btn, "clicked", G_CALLBACK(on_record), NULL);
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
