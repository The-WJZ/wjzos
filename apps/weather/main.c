#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#define APP_ID "com.thewjz.weather"
static GtkWidget *temp_label;
static GtkWidget *desc_label;
static GtkWidget *icon_label;
static GtkWidget *detail_label;
static void refresh_weather(GtkButton *btn, gpointer data) {
    /* 使用 wttr.in 获取天气 */
    char buf[2048];
    FILE *p = popen("curl -s 'wttr.in/?format=%C|%t|%h|%w|%p' 2>/dev/null", "r");
    if (p) { size_t n = fread(buf, 1, sizeof(buf)-1, p); buf[n] = 0; pclose(p);
        char *tok = strtok(buf, "|");
        if (tok) { gtk_label_set_text(GTK_LABEL(desc_label), tok); }
        tok = strtok(NULL, "|");
        if (tok) { gtk_label_set_text(GTK_LABEL(temp_label), tok); }
    }
}
static void activate(GtkApplication *app, gpointer data) {
    wjz_log_app_open("weather");
    GtkWidget *win = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "天气");
    gtk_window_set_default_size(GTK_WINDOW(win), 360, 400);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);
    gtk_widget_set_vexpand(box, TRUE);
    gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
    icon_label = gtk_label_new("🌤️");
    gtk_widget_add_css_class(icon_label, "title-1");
    gtk_box_append(GTK_BOX(box), icon_label);
    temp_label = gtk_label_new("--°C");
    gtk_widget_add_css_class(temp_label, "title-1");
    gtk_box_append(GTK_BOX(box), temp_label);
    desc_label = gtk_label_new("正在获取天气…");
    gtk_widget_add_css_class(desc_label, "dim-label");
    gtk_box_append(GTK_BOX(box), desc_label);
    detail_label = gtk_label_new("");
    gtk_box_append(GTK_BOX(box), detail_label);
    GtkWidget *ref_btn = gtk_button_new_with_label("刷新");
    gtk_widget_add_css_class(ref_btn, "suggested-action");
    g_signal_connect(ref_btn, "clicked", G_CALLBACK(refresh_weather), NULL);
    gtk_box_append(GTK_BOX(box), ref_btn);
    refresh_weather(NULL, NULL);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}
int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
