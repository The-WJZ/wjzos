/*
 * WJZOS 相机 — 拍照与录像
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"

#define APP_ID "com.thewjz.camera"

static GtkWidget *preview;
static GtkWidget *capture_btn;
static GtkWidget *switch_btn;
static GtkWidget *mode_label;
static GtkWidget *count_label;
static GtkWidget *timer_label;
static bool recording = false;
static int camera_id = 0;
static int photo_count = 0;
static guint record_timer = 0;
static int record_seconds = 0;

static void update_record_timer(void) {
    record_seconds++;
    int m = record_seconds / 60, s = record_seconds % 60;
    char buf[16]; snprintf(buf, sizeof(buf), "🔴 %02d:%02d", m, s);
    gtk_label_set_text(GTK_LABEL(timer_label), buf);
}

static gboolean camera_timer_cb(gpointer d) { update_record_timer(); return TRUE; }

static void on_capture(GtkButton *btn, gpointer data) {
    const char *home = g_get_home_dir();
    char path[512];
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char ts[32]; strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", tm);

    if (recording) {
        /* 停止录像 */
        svc_camera_stop_record();
        recording = false;
        if (record_timer) { g_source_remove(record_timer); record_timer = 0; }
        gtk_button_set_label(btn, "拍照");
        gtk_widget_remove_css_class(btn, "destructive-action");
        gtk_widget_add_css_class(btn, "suggested-action");
        gtk_label_set_text(GTK_LABEL(timer_label), "");
        wjz_log_action(WJZ_CAT_APP, "stop_record", "");
    } else {
        snprintf(path, sizeof(path), "%s/Pictures/WJZOS_%s.jpg", home ? home : "/tmp", ts);
        int rc = svc_camera_capture(path);
        if (rc == 0) {
            photo_count++;
            char count[32]; snprintf(count, sizeof(count), "已拍 %d 张", photo_count);
            gtk_label_set_text(GTK_LABEL(count_label), count);
            wjz_log_file_op("camera_capture", path);
        }
    }
}

static void on_record(GtkButton *btn, gpointer data) {
    if (recording) return;

    const char *home = g_get_home_dir();
    char path[512];
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char ts[32]; strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", tm);
    snprintf(path, sizeof(path), "%s/Videos/WJZOS_%s.mp4", home ? home : "/tmp", ts);

    svc_camera_start_record(path);
    recording = true;
    record_seconds = 0;
    record_timer = g_timeout_add(1000, camera_timer_cb, NULL);

    gtk_button_set_label(GTK_BUTTON(capture_btn), "停止");
    gtk_widget_remove_css_class(capture_btn, "suggested-action");
    gtk_widget_add_css_class(capture_btn, "destructive-action");
    wjz_log_action(WJZ_CAT_APP, "start_record", path);
}

static void on_switch(GtkButton *btn, gpointer data) {
    svc_camera_switch();
    camera_id = !camera_id;
    gtk_label_set_text(GTK_LABEL(mode_label), camera_id ? "前置" : "后置");
}

static void activate(GtkApplication *application, gpointer data) {
    wjz_log_app_open("camera");
    svc_camera_init();
    svc_camera_open(0);

    /* 确保目录存在 */
    const char *home = g_get_home_dir();
    char pic_dir[256], vid_dir[256];
    snprintf(pic_dir, sizeof(pic_dir), "%s/Pictures", home ? home : "/tmp");
    snprintf(vid_dir, sizeof(vid_dir), "%s/Videos", home ? home : "/tmp");
    mkdir(pic_dir, 0755); mkdir(vid_dir, 0755);

    GtkWidget *win = adw_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(win), "相机");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 600);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(box, TRUE);

    /* 预览区域 */
    preview = gtk_picture_new();
    gtk_widget_set_vexpand(preview, TRUE);
    gtk_widget_set_size_request(preview, -1, 400);
    gtk_box_append(GTK_BOX(box), preview);

    /* 状态栏 */
    GtkWidget *status_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_start(status_box, 16);
    gtk_widget_set_margin_end(status_box, 16);
    gtk_widget_set_margin_top(status_box, 8);

    mode_label = gtk_label_new("后置");
    gtk_widget_add_css_class(mode_label, "dim-label");
    gtk_box_append(GTK_BOX(status_box), mode_label);

    count_label = gtk_label_new("已拍 0 张");
    gtk_widget_set_hexpand(count_label, TRUE);
    gtk_widget_add_css_class(count_label, "dim-label");
    gtk_box_append(GTK_BOX(status_box), count_label);

    timer_label = gtk_label_new("");
    gtk_widget_add_css_class(timer_label, "error");
    gtk_box_append(GTK_BOX(status_box), timer_label);

    gtk_box_append(GTK_BOX(box), status_box);

    /* 控制按钮 */
    GtkWidget *ctrl_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24);
    gtk_widget_set_halign(ctrl_box, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(ctrl_box, 16);
    gtk_widget_set_margin_bottom(ctrl_box, 24);

    /* 切换摄像头 */
    switch_btn = gtk_button_new();
    GtkWidget *switch_icon = gtk_image_new_from_icon_name("camera-switch-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(switch_icon), 24);
    gtk_button_set_child(GTK_BUTTON(switch_btn), switch_icon);
    gtk_widget_set_size_request(switch_btn, 48, 48);
    g_signal_connect(switch_btn, "clicked", G_CALLBACK(on_switch), NULL);
    gtk_box_append(GTK_BOX(ctrl_box), switch_btn);

    /* 拍照/录像 */
    capture_btn = gtk_button_new_with_label("拍照");
    gtk_widget_add_css_class(capture_btn, "suggested-action");
    gtk_widget_set_size_request(capture_btn, 72, 72);
    g_signal_connect(capture_btn, "clicked", G_CALLBACK(on_capture), NULL);
    gtk_box_append(GTK_BOX(ctrl_box), capture_btn);

    /* 录像按钮 */
    GtkWidget *rec_btn = gtk_button_new_with_label("录像");
    gtk_widget_set_size_request(rec_btn, 48, 48);
    g_signal_connect(rec_btn, "clicked", G_CALLBACK(on_record), NULL);
    gtk_box_append(GTK_BOX(ctrl_box), rec_btn);

    gtk_box_append(GTK_BOX(box), ctrl_box);

    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
