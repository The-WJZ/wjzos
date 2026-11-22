/*
 * calendar.c — WJZOS 日历 (美化版)
 * 月视图 + 日程列表
 */
#include <gtk/gtk.h>
#include <adwaita.h>
#include <time.h>

#define CSS "
.cal-window { background: @theme_bg_color; }
.cal-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.cal-month-nav { padding: 8px 16px; display: flex; align-items: center; }
.cal-month-label { font-size: 20px; font-weight: 600; flex: 1; text-align: center; }
.cal-nav-btn { min-width: 36px; min-height: 36px; border-radius: 18px; font-size: 18px; background: transparent; }
.cal-nav-btn:hover { background: alpha(@borders, 0.15); }
.cal-weekdays { padding: 8px 16px; }
.cal-weekday { font-size: 12px; font-weight: 600; opacity: 0.5; text-align: center; min-width: 48px; }
.cal-grid { padding: 0 16px; }
.cal-day { min-width: 48px; min-height: 48px; border-radius: 24px; font-size: 15px; text-align: center; padding: 12px 0; }
.cal-day:hover { background: alpha(@accent_bg_color, 0.1); }
.cal-day.today { background: @accent_bg_color; color: @accent_fg_color; font-weight: 700; }
.cal-day.other-month { opacity: 0.3; }
.cal-day.has-event { position: relative; }
.cal-day.has-event::after { content: '●'; font-size: 6px; color: @accent_bg_color; position: absolute; bottom: 4px; }
.cal-events { padding: 16px; }
.cal-event-card { padding: 14px 16px; margin: 4px 0; border-radius: 12px; border-left: 4px solid; }
.cal-event-time { font-size: 12px; opacity: 0.6; }
.cal-event-title { font-size: 16px; font-weight: 600; margin-top: 4px; }
.cal-event-loc { font-size: 13px; opacity: 0.5; margin-top: 2px; }
"

typedef struct { const char *time; const char *title; const char *loc; const char *color; } Event;

static Event events[] = {
    {"09:00 - 10:00", "团队晨会", "会议室 A", "#FF6B6B"},
    {"11:00 - 12:00", "代码评审", "线上", "#4ECDC4"},
    {"14:00 - 15:30", "产品讨论", "会议室 B", "#45B7D1"},
    {"18:00 - 19:00", "健身", "健身房", "#96CEB4"},
};

static GtkWidget *create_event_card(const Event *e) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(card, "cal-event-card");
    char css[128]; snprintf(css, sizeof(css), "border-left-color: %s; background: alpha(%s, 0.08);", e->color, e->color);
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(card),
        GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);

    GtkWidget *time = gtk_label_new(e->time);
    gtk_widget_add_css_class(time, "cal-event-time");
    gtk_label_set_xalign(GTK_LABEL(time), 0);
    gtk_box_append(GTK_BOX(card), time);

    GtkWidget *title = gtk_label_new(e->title);
    gtk_widget_add_css_class(title, "cal-event-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_box_append(GTK_BOX(card), title);

    GtkWidget *loc = gtk_label_new(e->loc);
    gtk_widget_add_css_class(loc, "cal-event-loc");
    gtk_label_set_xalign(GTK_LABEL(loc), 0);
    gtk_box_append(GTK_BOX(card), loc);

    return card;
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "日历");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 640);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "cal-window");

    /* 标题 */
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char month_str[32]; strftime(month_str, sizeof(month_str), "%Y年%m月", t);

    GtkWidget *header = gtk_label_new("日历");
    gtk_widget_add_css_class(header, "cal-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    /* 月份导航 */
    GtkWidget *nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(nav, "cal-month-nav");
    GtkWidget *prev = gtk_button_new_with_label("‹");
    gtk_widget_add_css_class(prev, "cal-nav-btn");
    gtk_box_append(GTK_BOX(nav), prev);
    GtkWidget *month = gtk_label_new(month_str);
    gtk_widget_add_css_class(month, "cal-month-label");
    gtk_box_append(GTK_BOX(nav), month);
    GtkWidget *next = gtk_button_new_with_label("›");
    gtk_widget_add_css_class(next, "cal-nav-btn");
    gtk_box_append(GTK_BOX(nav), next);
    gtk_box_append(GTK_BOX(vbox), nav);

    /* 星期标题 */
    GtkWidget *weekdays = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(weekdays, "cal-weekdays");
    gtk_widget_set_homogeneous(weekdays, TRUE);
    const char *days[] = {"日", "一", "二", "三", "四", "五", "六"};
    for (int i = 0; i < 7; i++) {
        GtkWidget *d = gtk_label_new(days[i]);
        gtk_widget_add_css_class(d, "cal-weekday");
        gtk_box_append(GTK_BOX(weekdays), d);
    }
    gtk_box_append(GTK_BOX(vbox), weekdays);

    /* 日历网格 */
    GtkWidget *grid = gtk_grid_new();
    gtk_widget_add_css_class(grid, "cal-grid");
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);

    int today = t->tm_mday;
    int wday = t->tm_wday;
    int days_in_month = 31;  /* 简化 */

    /* 上月末尾 */
    int start_day = (wday - (today % 7) + 7) % 7;
    for (int i = 0; i < start_day; i++) {
        GtkWidget *d = gtk_label_new("");
        gtk_widget_add_css_class(d, "cal-day other-month");
        gtk_grid_attach(GTK_GRID(grid), d, i, 0, 1, 1);
    }

    /* 本月 */
    int row = 0;
    for (int d = 1; d <= days_in_month; d++) {
        char buf[4]; snprintf(buf, sizeof(buf), "%d", d);
        GtkWidget *day = gtk_label_new(buf);
        gtk_widget_add_css_class(day, "cal-day");
        if (d == today) gtk_widget_add_css_class(day, "today");
        if (d == 9 || d == 15 || d == 22) gtk_widget_add_css_class(day, "has-event");
        int col = (start_day + d - 1) % 7;
        if (col == 0 && d > 1) row++;
        gtk_grid_attach(GTK_GRID(grid), day, col, row, 1, 1);
    }
    gtk_box_append(GTK_BOX(vbox), grid);

    /* 今日日程 */
    GtkWidget *events_label = gtk_label_new("今日日程");
    PangoAttrList *attrs = pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_size_new(18 * PANGO_SCALE));
    pango_attr_list_insert(attrs, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    gtk_label_set_attributes(GTK_LABEL(events_label), attrs);
    pango_attr_list_unref(attrs);
    gtk_label_set_xalign(GTK_LABEL(events_label), 0);
    gtk_widget_set_margin_start(events_label, 16);
    gtk_widget_set_margin_top(events_label, 16);
    gtk_box_append(GTK_BOX(vbox), events_label);

    for (int i = 0; i < 4; i++)
        gtk_box_append(GTK_BOX(vbox), create_event_card(&events[i]));

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
