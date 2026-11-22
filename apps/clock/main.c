/*
 * WJZOS Clock — 时钟
 * 包名: The-wjz   开发者: The-wjz
 */
#define _GNU_SOURCE
#include <adwaita.h>
#include <gtk/gtk.h>
#include <time.h>
#include <math.h>

#define APP_ID "com.thewjz.clock"

typedef struct {
    GtkWidget  *clock_area;
    GtkLabel   *time_label;
    GtkLabel   *date_label;
    guint       timer_id;
} ClockApp;

/* ── 绘制模拟时钟 ────────────────────────────────────────── */

static void draw_clock(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer data) {
    double cx = w / 2.0, cy = h / 2.0;
    double r = MIN(cx, cy) - 8;

    time_t now = time(NULL);
    struct tm *tm = localtime(&now);

    /* 背景圆 */
    cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
    cairo_set_source_rgba(cr, 0.15, 0.15, 0.18, 1.0);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 0.4, 0.4, 0.45, 1.0);
    cairo_set_line_width(cr, 2);
    cairo_stroke(cr);

    /* 刻度 */
    for (int i = 0; i < 12; i++) {
        double angle = i * M_PI / 6 - M_PI / 2;
        double inner = r * 0.85;
        double outer = r * 0.95;
        cairo_move_to(cr, cx + inner * cos(angle), cy + inner * sin(angle));
        cairo_line_to(cr, cx + outer * cos(angle), cy + outer * sin(angle));
        cairo_set_source_rgba(cr, 0.8, 0.8, 0.85, 1.0);
        cairo_set_line_width(cr, i % 3 == 0 ? 3 : 1.5);
        cairo_stroke(cr);
    }

    /* 分针 */
    double min_angle = (tm->tm_min + tm->tm_sec / 60.0) * M_PI / 30 - M_PI / 2;
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + r * 0.7 * cos(min_angle), cy + r * 0.7 * sin(min_angle));
    cairo_set_source_rgba(cr, 0.9, 0.9, 0.9, 1.0);
    cairo_set_line_width(cr, 2.5);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_stroke(cr);

    /* 时针 */
    double hour_angle = ((tm->tm_hour % 12) + tm->tm_min / 60.0) * M_PI / 6 - M_PI / 2;
    cairo_move_to(cr, cx, cy);
    cairo_line_to(cr, cx + r * 0.5 * cos(hour_angle), cy + r * 0.5 * sin(hour_angle));
    cairo_set_source_rgba(cr, 1.0, 0.85, 0.3, 1.0);
    cairo_set_line_width(cr, 3.5);
    cairo_stroke(cr);

    /* 秒针 */
    double sec_angle = tm->tm_sec * M_PI / 30 - M_PI / 2;
    cairo_move_to(cr, cx - r * 0.1 * cos(sec_angle), cy - r * 0.1 * sin(sec_angle));
    cairo_line_to(cr, cx + r * 0.8 * cos(sec_angle), cy + r * 0.8 * sin(sec_angle));
    cairo_set_source_rgba(cr, 1.0, 0.35, 0.35, 0.9);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);

    /* 中心点 */
    cairo_arc(cr, cx, cy, 4, 0, 2 * M_PI);
    cairo_set_source_rgba(cr, 1.0, 0.35, 0.35, 1.0);
    cairo_fill(cr);
}

/* ── 数字时钟更新 ────────────────────────────────────────── */

static gboolean tick(gpointer data) {
    ClockApp *c = data;
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);

    char time_buf[32], date_buf[64];
    strftime(time_buf, sizeof(time_buf), "%H:%M:%S", tm);
    strftime(date_buf, sizeof(date_buf), "%Y年%m月%d日 %A", tm);

    gtk_label_set_text(c->time_label, time_buf);
    gtk_label_set_text(c->date_label, date_buf);

    gtk_widget_queue_draw(c->clock_area);
    return G_SOURCE_CONTINUE;
}

/* ── 激活 ────────────────────────────────────────────────── */

static void activate(GtkApplication *app, gpointer user_data) {
    ClockApp *c = g_new0(ClockApp, 1);

    /* 模拟时钟 */
    c->clock_area = gtk_drawing_area_new();
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(c->clock_area), draw_clock, c, NULL);
    gtk_widget_set_size_request(c->clock_area, 280, 280);
    gtk_widget_set_vexpand(c->clock_area, TRUE);

    /* 数字时钟 */
    c->time_label = GTK_LABEL(gtk_label_new(NULL));
    gtk_widget_add_css_class(GTK_WIDGET(c->time_label), "title-1");
    c->date_label = GTK_LABEL(gtk_label_new(NULL));
    gtk_widget_add_css_class(GTK_WIDGET(c->date_label), "dim-label");

    /* 布局 */
    GtkWidget *center = gtk_center_box_new();
    gtk_center_box_set_child(GTK_CENTER_BOX(center), c->clock_area);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(vbox, 24);
    gtk_widget_set_margin_end(vbox, 24);
    gtk_widget_set_margin_top(vbox, 24);
    gtk_widget_set_margin_bottom(vbox, 24);
    gtk_box_append(GTK_BOX(vbox), center);
    gtk_widget_set_halign(GTK_WIDGET(c->time_label), GTK_ALIGN_CENTER);
    gtk_widget_set_halign(GTK_WIDGET(c->date_label), GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(vbox), GTK_WIDGET(c->time_label));
    gtk_box_append(GTK_BOX(vbox), GTK_WIDGET(c->date_label));

    /* 秒表标签页（简化） */
    GtkWidget *sw_label = gtk_label_new("秒表功能开发中…");
    gtk_widget_add_css_class(sw_label, "dim-label");
    gtk_widget_set_vexpand(sw_label, TRUE);

    /* 标签页容器 */
    AdwViewStack *stack = ADW_VIEW_STACK(adw_view_stack_new());
    adw_view_stack_add_titled(stack, vbox, "clock", "时钟");
    adw_view_stack_add_titled(stack, sw_label, "stopwatch", "秒表");

    GtkWidget *switcher_title = adw_view_switcher_title_new();
    adw_view_switcher_title_set_stack(switcher_title, stack);

    GtkWidget *header = adw_header_bar_new();
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), switcher_title);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(root), header);
    gtk_box_append(GTK_BOX(root), GTK_WIDGET(stack));

    /* 窗口 */
    GtkWidget *win = adw_application_window_new(app);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), root);
    gtk_window_set_title(GTK_WINDOW(win), "时钟");
    gtk_window_set_default_size(GTK_WINDOW(win), 360, 560);

    /* 启动计时器 */
    c->timer_id = g_timeout_add(1000, tick, c);
    tick(c);

    gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
