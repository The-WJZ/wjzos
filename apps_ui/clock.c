/*
 * clock.c — WJZOS 时钟 (美化版)
 * 模拟表盘 + 数字时钟 + 闹钟/秒表/计时器标签页
 */
#include <gtk/gtk.h>
#include <adwaita.h>
#include <math.h>
#include <time.h>

#define CSS "
.clock-window { background: @theme_bg_color; }
.clock-face { min-width: 280px; min-height: 280px; }
.clock-digital { font-size: 56px; font-weight: 200; color: @theme_fg_color; padding: 16px; }
.clock-date { font-size: 16px; opacity: 0.6; }
.clock-tabs { margin: 16px; }
.clock-tab-btn { padding: 12px 24px; border-radius: 12px; font-size: 14px; min-width: 80px; }
.clock-tab-btn:checked { background: @accent_bg_color; color: @accent_fg_color; }
.clock-alarm-item { padding: 16px; border-radius: 12px; margin: 4px 16px; background: @card_bg_color; }
.clock-alarm-time { font-size: 32px; font-weight: 300; }
.clock-alarm-label { font-size: 13px; opacity: 0.6; }
.clock-stopwatch { font-size: 72px; font-weight: 200; font-variant-numeric: tabular-nums; }
.clock-sw-btn { min-width: 72px; min-height: 72px; border-radius: 36px; margin: 0 8px; }
.clock-sw-start { background: #00C853; color: white; }
.clock-sw-stop { background: #FF3D00; color: white; }
.clock-sw-lap { background: @card_bg_color; }
"

static gboolean draw_clock(GtkWidget *widget, cairo_t *cr, int w, int h) {
    double cx = w / 2.0, cy = h / 2.0, r = MIN(cx, cy) - 10;

    /* 背景圆 */
    cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
    cairo_set_source_rgb(cr, 0.12, 0.12, 0.14);
    cairo_fill(cr);

    /* 刻度 */
    for (int i = 0; i < 60; i++) {
        double angle = i * M_PI / 30 - M_PI / 2;
        double len = (i % 5 == 0) ? 15 : 6;
        double width = (i % 5 == 0) ? 2.5 : 1;
        double x1 = cx + (r - len) * cos(angle);
        double y1 = cy + (r - len) * sin(angle);
        double x2 = cx + (r - 3) * cos(angle);
        double y2 = cy + (r - 3) * sin(angle);
        cairo_set_source_rgba(cr, 1, 1, 1, (i % 5 == 0) ? 0.9 : 0.3);
        cairo_set_line_width(cr, width);
        cairo_move_to(cr, x1, y1);
        cairo_line_to(cr, x2, y2);
        cairo_stroke(cr);
    }

    /* 数字 */
    cairo_set_source_rgba(cr, 1, 1, 1, 0.9);
    cairo_set_font_size(cr, 18);
    for (int i = 1; i <= 12; i++) {
        double angle = i * M_PI / 6 - M_PI / 2;
        char buf[4];
        snprintf(buf, sizeof(buf), "%d", i);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, buf, &ext);
        double x = cx + (r - 30) * cos(angle) - ext.width / 2;
        double y = cy + (r - 30) * sin(angle) + ext.height / 2;
        cairo_move_to(cr, x, y);
        cairo_show_text(cr, buf);
    }

    /* 当前时间 */
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    double sec = t->tm_sec + (double)(clock() % CLOCKS_PER_SEC) / CLOCKS_PER_SEC;
    double min = t->tm_min + sec / 60.0;
    double hr = t->tm_hour % 12 + min / 60.0;

    /* 时针 */
    double ha = hr * M_PI / 6 - M_PI / 2;
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_set_line_width(cr, 4);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + (r * 0.5) * cos(ha), cy + (r * 0.5) * sin(ha));
    cairo_stroke(cr);

    /* 分针 */
    double ma = min * M_PI / 30 - M_PI / 2;
    cairo_set_line_width(cr, 3);
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + (r * 0.7) * cos(ma), cy + (r * 0.7) * sin(ma));
    cairo_stroke(cr);

    /* 秒针 */
    double sa = sec * M_PI / 30 - M_PI / 2;
    cairo_set_source_rgb(cr, 1, 0.3, 0.3);
    cairo_set_line_width(cr, 1.5);
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + (r * 0.8) * cos(sa), cy + (r * 0.8) * sin(sa));
    cairo_stroke(cr);

    /* 中心点 */
    cairo_arc(cr, cx, cy, 4, 0, 2 * M_PI);
    cairo_set_source_rgb(cr, 1, 0.3, 0.3);
    cairo_fill(cr);

    return TRUE;
}

static gboolean on_draw(GtkWidget *widget, cairo_t *cr, gpointer data) {
    int w = gtk_widget_get_width(widget);
    int h = gtk_widget_get_height(widget);
    return draw_clock(widget, cr, w, h);
}

static gboolean tick(gpointer data) {
    gtk_widget_queue_draw(GTK_WIDGET(data));
    return G_SOURCE_CONTINUE;
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "时钟");
    gtk_window_set_default_size(GTK_WINDOW(win), 360, 600);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "clock-window");

    /* 表盘 */
    GtkWidget *clock_area = gtk_drawing_area_new();
    gtk_widget_add_css_class(clock_area, "clock-face");
    gtk_widget_set_size_request(clock_area, 280, 280);
    gtk_widget_set_vexpand(clock_area, TRUE);
    gtk_widget_set_valign(clock_area, GTK_ALIGN_CENTER);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(clock_area), on_draw, NULL, NULL);
    g_timeout_add(1000, tick, clock_area);
    gtk_box_append(GTK_BOX(vbox), clock_area);

    /* 数字时钟 */
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char time_buf[16], date_buf[64];
    strftime(time_buf, sizeof(time_buf), "%H:%M:%S", t);
    strftime(date_buf, sizeof(date_buf), "%Y年%m月%d日 %A", t);

    GtkWidget *digital = gtk_label_new(time_buf);
    gtk_widget_add_css_class(digital, "clock-digital");
    gtk_box_append(GTK_BOX(vbox), digital);

    GtkWidget *date_label = gtk_label_new(date_buf);
    gtk_widget_add_css_class(date_label, "clock-date");
    gtk_box_append(GTK_BOX(vbox), date_label);

    /* 标签页 */
    GtkWidget *tabs = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(tabs, "clock-tabs");
    gtk_widget_set_halign(tabs, GTK_ALIGN_CENTER);
    const char *tab_names[] = {"⏰ 闹钟", "⏱ 秒表", "⏳ 计时器"};
    for (int i = 0; i < 3; i++) {
        GtkWidget *btn = gtk_toggle_button_new_with_label(tab_names[i]);
        gtk_widget_add_css_class(btn, "clock-tab-btn");
        gtk_box_append(GTK_BOX(tabs), btn);
    }
    gtk_box_append(GTK_BOX(vbox), tabs);

    gtk_window_set_child(GTK_WINDOW(win), vbox);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
