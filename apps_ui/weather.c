/*
 * weather.c — WJZOS 天气 (美化版)
 * 渐变背景，大温度数字，天气图标，多日预报
 */
#include <gtk/gtk.h>
#include <adwaita.h>
#include "wjzhal.h"

#define CSS "
.weather-window { background: linear-gradient(180deg, #4A90D9, #357ABD); min-height: 600px; }
.weather-main { padding: 40px 20px; text-align: center; }
.weather-icon { font-size: 96px; margin-bottom: 8px; }
.weather-temp { font-size: 80px; font-weight: 100; color: white; }
.weather-desc { font-size: 20px; color: alpha(white, 0.9); margin-top: 4px; }
.weather-location { font-size: 16px; color: alpha(white, 0.7); margin-top: 8px; }
.weather-details { padding: 20px; }
.weather-detail-card { background: alpha(white, 0.15); border-radius: 16px; padding: 16px; margin: 4px; min-width: 100px; }
.weather-detail-label { font-size: 12px; color: alpha(white, 0.7); }
.weather-detail-value { font-size: 20px; font-weight: 600; color: white; margin-top: 4px; }
.weather-forecast { padding: 16px; }
.weather-forecast-card { background: alpha(white, 0.12); border-radius: 12px; padding: 12px 8px; margin: 0 4px; min-width: 64px; text-align: center; }
.weather-forecast-day { font-size: 12px; color: alpha(white, 0.7); }
.weather-forecast-icon { font-size: 28px; margin: 6px 0; }
.weather-forecast-temp { font-size: 14px; color: white; }
.weather-forecast-high { font-weight: 600; }
.weather-forecast-low { opacity: 0.6; }
.weather-hourly { padding: 12px 16px; }
.weather-hourly-item { text-align: center; margin: 0 8px; min-width: 48px; }
.weather-hourly-time { font-size: 12px; color: alpha(white, 0.7); }
.weather-hourly-icon { font-size: 24px; margin: 4px 0; }
.weather-hourly-temp { font-size: 14px; color: white; }
"

static const char *weather_icon(const char *condition) {
    if (strstr(condition, "晴") || strstr(condition, "Clear")) return "☀️";
    if (strstr(condition, "多云") || strstr(condition, "Cloud")) return "⛅";
    if (strstr(condition, "阴") || strstr(condition, "Overcast")) return "☁️";
    if (strstr(condition, "雨") || strstr(condition, "Rain")) return "🌧️";
    if (strstr(condition, "雪") || strstr(condition, "Snow")) return "❄️";
    if (strstr(condition, "雷") || strstr(condition, "Thunder")) return "⛈️";
    if (strstr(condition, "雾") || strstr(condition, "Fog")) return "🌫️";
    return "🌤️";
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "天气");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 700);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "weather-window");

    /* 主要天气 */
    GtkWidget *main_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(main_box, "weather-main");

    GtkWidget *icon = gtk_label_new("☀️");
    gtk_widget_add_css_class(icon, "weather-icon");
    gtk_box_append(GTK_BOX(main_box), icon);

    GtkWidget *temp = gtk_label_new("28°");
    gtk_widget_add_css_class(temp, "weather-temp");
    gtk_box_append(GTK_BOX(main_box), temp);

    GtkWidget *desc = gtk_label_new("晴朗");
    gtk_widget_add_css_class(desc, "weather-desc");
    gtk_box_append(GTK_BOX(main_box), desc);

    GtkWidget *loc = gtk_label_new("📍 北京市");
    gtk_widget_add_css_class(loc, "weather-location");
    gtk_box_append(GTK_BOX(main_box), loc);
    gtk_box_append(GTK_BOX(vbox), main_box);

    /* 详情卡片 */
    GtkWidget *details = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(details, "weather-details");
    gtk_widget_set_homogeneous(details, TRUE);

    struct { const char *label; const char *value; } detail_items[] = {
        {"💧 湿度", "45%"},  {"💨 风速", "12 km/h"},
        {"🌡 体感", "30°"},   {"👁 能见度", "10 km"},
        {"☀ UV", "6 高"},    {"🌅 日落", "19:32"},
    };
    for (int i = 0; i < 6; i++) {
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_add_css_class(card, "weather-detail-card");
        GtkWidget *label = gtk_label_new(detail_items[i].label);
        gtk_widget_add_css_class(label, "weather-detail-label");
        gtk_box_append(GTK_BOX(card), label);
        GtkWidget *value = gtk_label_new(detail_items[i].value);
        gtk_widget_add_css_class(value, "weather-detail-value");
        gtk_box_append(GTK_BOX(card), value);
        gtk_box_append(GTK_BOX(details), card);
    }
    gtk_box_append(GTK_BOX(vbox), details);

    /* 逐小时预报 */
    GtkWidget *hourly = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(hourly, "weather-hourly");
    gtk_widget_set_homogeneous(hourly, TRUE);
    struct { const char *time; const char *icon; const char *temp; } hours[] = {
        {"现在", "☀️", "28°"}, {"14时", "⛅", "29°"}, {"15时", "⛅", "28°"},
        {"16时", "☁️", "27°"}, {"17时", "🌧️", "25°"}, {"18时", "🌧️", "23°"},
    };
    for (int i = 0; i < 6; i++) {
        GtkWidget *item = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_add_css_class(item, "weather-hourly-item");
        gtk_box_append(GTK_BOX(item), gtk_label_new_with_mnemonic(hours[i].time));
        gtk_box_append(GTK_BOX(item), gtk_label_new(hours[i].icon));
        gtk_box_append(GTK_BOX(item), gtk_label_new(hours[i].temp));
        gtk_box_append(GTK_BOX(hourly), item);
    }
    gtk_box_append(GTK_BOX(vbox), hourly);

    /* 多日预报 */
    GtkWidget *forecast = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(forecast, "weather-forecast");
    gtk_widget_set_homogeneous(forecast, TRUE);
    struct { const char *day; const char *icon; const char *high; const char *low; } days[] = {
        {"今天", "☀️", "31°", "22°"}, {"明天", "⛅", "29°", "21°"}, {"周三", "🌧️", "25°", "19°"},
        {"周四", "☀️", "30°", "22°"}, {"周五", "⛅", "28°", "20°"},
    };
    for (int i = 0; i < 5; i++) {
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_add_css_class(card, "weather-forecast-card");
        gtk_box_append(GTK_BOX(card), gtk_label_new(days[i].day));
        gtk_box_append(GTK_BOX(card), gtk_label_new(days[i].icon));
        char tmp[16]; snprintf(tmp, sizeof(tmp), "%s/%s", days[i].high, days[i].low);
        gtk_box_append(GTK_BOX(card), gtk_label_new(tmp));
        gtk_box_append(GTK_BOX(forecast), card);
    }
    gtk_box_append(GTK_BOX(vbox), forecast);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
