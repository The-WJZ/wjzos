#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#define APP_ID "com.thewjz.calendar"
static void activate(GtkApplication *app, gpointer data) {
    wjz_log_app_open("calendar");
    GtkWidget *win = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "日历");
    gtk_window_set_default_size(GTK_WINDOW(win), 360, 500);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 16); gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);
    GtkWidget *title = gtk_label_new(NULL);
    time_t now = time(NULL); struct tm *tm = localtime(&now);
    char buf[64]; strftime(buf, sizeof(buf), "%Y年%m月", tm);
    char *markup = g_strdup_printf("<span size='x-large' weight='bold'>📅 %s</span>", buf);
    gtk_label_set_markup(GTK_LABEL(title), markup); g_free(markup);
    gtk_box_append(GTK_BOX(box), title);
    /* 日历网格 */
    GtkWidget *cal = gtk_calendar_new();
    gtk_widget_set_vexpand(cal, TRUE);
    gtk_box_append(GTK_BOX(box), cal);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}
int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
