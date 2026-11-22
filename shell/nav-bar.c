#include "nav-bar.h"

struct _WjzNavBar {
    GtkWidget parent;
    GtkWidget *hbox;
};

G_DEFINE_TYPE(WjzNavBar, wjz_nav_bar, GTK_TYPE_WIDGET)

extern void wjz_shell_toggle_quick_settings(void);

static void on_back(GtkButton *b, gpointer d) {
    g_spawn_command_line_async("swaymsg focus left &", NULL);
}
static void on_home(GtkButton *b, gpointer d) {
    /* 打开启动器 (Super 键) */
    g_spawn_command_line_async("swaymsg 'fullscreen disable' &", NULL);
}
static void on_recent(GtkButton *b, gpointer d) {
    /* 多任务视图 */
    g_spawn_command_line_async("swaymsg 'workspace next' &", NULL);
}

static void wjz_nav_bar_init(WjzNavBar *self) {
    self->hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(self->hbox, "nav-bar");
    gtk_widget_set_halign(self->hbox, GTK_ALIGN_CENTER);
    gtk_widget_set_parent(self->hbox, GTK_WIDGET(self));

    GtkWidget *back = gtk_button_new_from_icon_name("go-previous-symbolic");
    gtk_widget_add_css_class(back, "nav-btn");
    g_signal_connect(back, "clicked", G_CALLBACK(on_back), NULL);
    gtk_box_append(GTK_BOX(self->hbox), back);

    GtkWidget *home = gtk_button_new_with_label("○");
    gtk_widget_add_css_class(home, "nav-btn");
    gtk_widget_add_css_class(home, "nav-btn-home");
    g_signal_connect(home, "clicked", G_CALLBACK(on_home), NULL);
    gtk_box_append(GTK_BOX(self->hbox), home);

    GtkWidget *recent = gtk_button_new_from_icon_name("view-app-grid-symbolic");
    gtk_widget_add_css_class(recent, "nav-btn");
    g_signal_connect(recent, "clicked", G_CALLBACK(on_recent), NULL);
    gtk_box_append(GTK_BOX(self->hbox), recent);
}

static void wjz_nav_bar_dispose(GObject *obj) {
    WjzNavBar *self = WJZ_NAV_BAR(obj);
    GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(self));
    if (child) gtk_widget_unparent(child);
    G_OBJECT_CLASS(wjz_nav_bar_parent_class)->dispose(obj);
}

static void wjz_nav_bar_class_init(WjzNavBarClass *klass) {
    G_OBJECT_CLASS(klass)->dispose = wjz_nav_bar_dispose;
}

WjzNavBar *wjz_nav_bar_new(void) {
    return g_object_new(WJZ_TYPE_NAV_BAR, NULL);
}