#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#define APP_ID "com.thewjz.browser"
static GtkWidget *url_entry;
static GtkWidget *web_view;
static void on_go(GtkButton *btn, gpointer data) {
    const char *url = gtk_editable_get_text(GTK_EDITABLE(url_entry));
    if (!*url) return;
    /* 使用 xdg-open 打开外部浏览器，或嵌入 WebKit */
    char cmd[512]; snprintf(cmd, sizeof(cmd), "xdg-open '%s' &", url);
    system(cmd);
    wjz_log_action(WJZ_CAT_NET, "browse", url);
}
static void on_url_activate(GtkEntry *entry, gpointer data) {
    on_go(NULL, NULL);
}
static void activate(GtkApplication *app, gpointer data) {
    wjz_log_app_open("browser");
    GtkWidget *win = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "浏览器");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 600);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 8); gtk_widget_set_margin_end(box, 8);
    gtk_widget_set_margin_top(box, 8);
    /* URL 栏 */
    GtkWidget *nav_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    url_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(url_entry), "输入网址…");
    gtk_widget_set_hexpand(url_entry, TRUE);
    g_signal_connect(url_entry, "activate", G_CALLBACK(on_url_activate), NULL);
    gtk_box_append(GTK_BOX(nav_box), url_entry);
    GtkWidget *go_btn = gtk_button_new_from_icon_name("go-jump-symbolic");
    g_signal_connect(go_btn, "clicked", G_CALLBACK(on_go), NULL);
    gtk_box_append(GTK_BOX(nav_box), go_btn);
    gtk_box_append(GTK_BOX(box), nav_box);
    /* Web 内容区域 (嵌入 WebKit 或提示) */
    GtkWidget *placeholder = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(placeholder),
        "<span size='large'>🌐</span>\n\n"
        "<span size='large'>WJZOS 浏览器</span>\n\n"
        "输入网址后按回车或点击箭头打开\n\n"
        "<small>底层使用系统默认浏览器引擎</small>");
    gtk_widget_set_vexpand(placeholder, TRUE);
    gtk_widget_set_valign(placeholder, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(box), placeholder);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}
int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
