/*
 * recorder.c — WJZOS 录音机 (美化版)
 * 波形动画，录音按钮，录音列表
 */
#include <gtk/gtk.h>
#include <adwaita.h>
#include <math.h>

#define CSS "
.rec-window { background: #000; }
.rec-display { padding: 40px 20px; min-height: 200px; }
.rec-wave { min-height: 80px; }
.rec-time { font-size: 48px; font-weight: 200; color: white; text-align: center; font-variant-numeric: tabular-nums; }
.rec-status { font-size: 14px; color: alpha(white, 0.5); text-align: center; margin-top: 8px; }
.rec-controls { padding: 20px; }
.rec-record-btn { min-width: 80px; min-height: 80px; border-radius: 40px; background: #FF3B30; color: white; font-size: 32px; border: 4px solid alpha(white, 0.2); box-shadow: 0 0 20px alpha(#FF3B30, 0.4); }
.rec-record-btn:hover { box-shadow: 0 0 30px alpha(#FF3B30, 0.6); }
.rec-record-btn:active { transform: scale(0.95); }
.rec-record-btn.recording { animation: pulse 1.5s infinite; background: #FF3B30; }
.rec-stop-btn { min-width: 56px; min-height: 56px; border-radius: 28px; background: #2C2C2E; color: white; font-size: 24px; }
.rec-list { padding: 16px; }
.rec-list-title { font-size: 18px; font-weight: 600; color: white; padding: 0 16px 12px; }
.rec-item { padding: 14px 16px; border-bottom: 1px solid alpha(white, 0.08); }
.rec-item-name { font-size: 16px; color: white; }
.rec-item-info { font-size: 13px; color: alpha(white, 0.5); margin-top: 2px; }
.rec-item-play { min-width: 36px; min-height: 36px; border-radius: 18px; background: alpha(white, 0.1); color: white; font-size: 16px; }
@keyframes pulse { 0%,100% { box-shadow: 0 0 20px alpha(#FF3B30, 0.4); } 50% { box-shadow: 0 0 40px alpha(#FF3B30, 0.7); } }
"

typedef struct { const char *name; const char *duration; const char *date; const char *size; } Recording;

static Recording recordings[] = {
    {"会议记录", "45:23", "今天 14:30", "12.3 MB"},
    {"语音备忘", "2:15", "昨天 09:10", "1.8 MB"},
    {"课堂笔记", "1:23:45", "周一 08:00", "45.2 MB"},
    {"灵感", "0:32", "上周五", "0.5 MB"},
};

static gboolean draw_waveform(GtkWidget *widget, cairo_t *cr, int w, int h) {
    static double phase = 0;
    phase += 0.1;

    cairo_set_source_rgba(cr, 1, 1, 1, 0.3);
    cairo_set_line_width(cr, 2);

    for (int x = 0; x < w; x += 3) {
        double y = h / 2.0 + sin(x * 0.02 + phase) * 20 * sin(x * 0.005 + phase * 0.5)
                   + rand() % 5 - 2;
        if (x == 0) cairo_move_to(cr, x, y);
        else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);
    return TRUE;
}

static void on_wave_draw(GtkWidget *widget, cairo_t *cr, gpointer data) {
    int w = gtk_widget_get_width(widget);
    int h = gtk_widget_get_height(widget);
    draw_waveform(widget, cr, w, h);
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "录音机");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 640);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "rec-window");

    /* 显示区 */
    GtkWidget *display = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(display, "rec-display");

    /* 波形 */
    GtkWidget *wave = gtk_drawing_area_new();
    gtk_widget_add_css_class(wave, "rec-wave");
    gtk_widget_set_size_request(wave, -1, 80);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(wave), on_wave_draw, NULL, NULL);
    gtk_box_append(GTK_BOX(display), wave);

    /* 时间 */
    GtkWidget *time_label = gtk_label_new("00:00.00");
    gtk_widget_add_css_class(time_label, "rec-time");
    gtk_box_append(GTK_BOX(display), time_label);

    GtkWidget *status = gtk_label_new("准备就绪");
    gtk_widget_add_css_class(status, "rec-status");
    gtk_box_append(GTK_BOX(display), status);
    gtk_box_append(GTK_BOX(vbox), display);

    /* 控制按钮 */
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(controls, "rec-controls");
    gtk_widget_set_halign(controls, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(controls, GTK_ALIGN_CENTER);
    gtk_widget_set_spacing(controls, 24);

    GtkWidget *stop_btn = gtk_button_new_with_label("⏹");
    gtk_widget_add_css_class(stop_btn, "rec-stop-btn");
    gtk_box_append(GTK_BOX(controls), stop_btn);

    GtkWidget *record_btn = gtk_button_new_with_label("●");
    gtk_widget_add_css_class(record_btn, "rec-record-btn");
    gtk_box_append(GTK_BOX(controls), record_btn);

    gtk_box_append(GTK_BOX(vbox), controls);

    /* 录音列表 */
    gtk_box_append(GTK_BOX(vbox), gtk_label_new(""));
    GtkWidget *list_title = gtk_label_new("最近录音");
    gtk_widget_add_css_class(list_title, "rec-list-title");
    gtk_label_set_xalign(GTK_LABEL(list_title), 0);
    gtk_box_append(GTK_BOX(vbox), list_title);

    for (int i = 0; i < 4; i++) {
        GtkWidget *item = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(item, "rec-item");
        gtk_widget_set_valign(item, GTK_ALIGN_CENTER);

        GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(info, TRUE);
        GtkWidget *name = gtk_label_new(recordings[i].name);
        gtk_widget_add_css_class(name, "rec-item-name");
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_box_append(GTK_BOX(info), name);
        char detail[128];
        snprintf(detail, sizeof(detail), "%s · %s · %s", recordings[i].duration, recordings[i].date, recordings[i].size);
        GtkWidget *desc = gtk_label_new(detail);
        gtk_widget_add_css_class(desc, "rec-item-info");
        gtk_label_set_xalign(GTK_LABEL(desc), 0);
        gtk_box_append(GTK_BOX(info), desc);
        gtk_box_append(GTK_BOX(item), info);

        GtkWidget *play = gtk_button_new_with_label("▶");
        gtk_widget_add_css_class(play, "rec-item-play");
        gtk_widget_set_valign(play, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(item), play);

        gtk_box_append(GTK_BOX(vbox), item);
    }

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
