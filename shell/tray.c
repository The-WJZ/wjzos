#include "tray.h"
#include <string.h>

struct _WjzTray {
    GtkWidget parent;
    GtkWidget *hbox;
};

G_DEFINE_TYPE(WjzTray, wjz_tray, GTK_TYPE_WIDGET)

static void wjz_tray_init(WjzTray *self) {
    self->hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_parent(self->hbox, GTK_WIDGET(self));
    /* SNI proxy tray items would be populated here */
}

static void wjz_tray_dispose(GObject *obj) {
    WjzTray *self = WJZ_TRAY(obj);
    GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(self));
    if (child) gtk_widget_unparent(child);
    G_OBJECT_CLASS(wjz_tray_parent_class)->dispose(obj);
}

static void wjz_tray_class_init(WjzTrayClass *klass) {
    G_OBJECT_CLASS(klass)->dispose = wjz_tray_dispose;
}

WjzTray *wjz_tray_new(void) {
    return g_object_new(WJZ_TYPE_TRAY, NULL);
}