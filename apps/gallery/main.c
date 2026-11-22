#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#define APP_ID "com.thewjz.gallery"
static GtkWidget *flow_box;
static void load_photos(void) {
    {
        GtkWidget *child;
        while ((child = gtk_widget_get_first_child(GTK_WIDGET(flow_box)))) {
            gtk_flow_box_remove(GTK_FLOW_BOX(flow_box), GTK_FLOW_BOX_CHILD(child));
        }
    }
    const char *home = g_get_home_dir();
    char dir[256]; snprintf(dir, sizeof(dir), "%s/Pictures", home ? home : "/tmp");
    DIR *d = opendir(dir); if (!d) return;
    struct dirent *ent; int count = 0;
    while ((ent = readdir(d)) && count < 200) {
        if (ent->d_name[0] == '.') continue;
        const char *ext = strrchr(ent->d_name, '.');
        if (!ext) continue;
        if (strcasecmp(ext, ".jpg") && strcasecmp(ext, ".png") && strcasecmp(ext, ".jpeg") &&
            strcasecmp(ext, ".gif") && strcasecmp(ext, ".webp")) continue;
        char path[512]; snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        GtkWidget *pic = gtk_picture_new_for_filename(path);
        gtk_widget_set_size_request(pic, 120, 120);
        gtk_picture_set_can_shrink(GTK_PICTURE(pic), TRUE);
        gtk_flow_box_append(GTK_FLOW_BOX(flow_box), pic);
        count++;
    }
    closedir(d);
}
static void activate(GtkApplication *app, gpointer data) {
    wjz_log_app_open("gallery");
    GtkWidget *win = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "相册");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 600);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 12); gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 12);
    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title), "<span size='large' weight='bold'>🖼️ 相册</span>");
    gtk_label_set_xalign(GTK_LABEL(title), 0); gtk_box_append(GTK_BOX(box), title);
    GtkWidget *scroll = gtk_scrolled_window_new();
    flow_box = gtk_flow_box_new();
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow_box), 4);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow_box), 4);
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow_box), GTK_SELECTION_SINGLE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), flow_box);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);
    load_photos();
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}
int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
