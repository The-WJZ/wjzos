#include "notification.h"
#include <string.h>

struct _WjzNotifyDaemon {
    GtkWidget parent;
    GtkWidget *revealer;
    GtkWidget *box;
    GtkWidget *icon_img;
    GtkWidget *title_lbl;
    GtkWidget *body_lbl;
    guint      hide_timer;
};

G_DEFINE_TYPE(WjzNotifyDaemon, wjz_notify_daemon, GTK_TYPE_WIDGET)

static void on_clicked(GtkGestureClick *g, int n, double x, double y, gpointer d) {
    WjzNotifyDaemon *self = d;
    gtk_revealer_set_reveal_child(GTK_REVEALER(self->revealer), FALSE);
    if (self->hide_timer) { g_source_remove(self->hide_timer); self->hide_timer = 0; }
}

static gboolean auto_hide(gpointer d) {
    WjzNotifyDaemon *self = d;
    gtk_revealer_set_reveal_child(GTK_REVEALER(self->revealer), FALSE);
    self->hide_timer = 0;
    return G_SOURCE_REMOVE;
}

static void wjz_notify_daemon_init(WjzNotifyDaemon *self) {
    self->revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(self->revealer), GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_revealer_set_transition_duration(GTK_REVEALER(self->revealer), 300);
    gtk_widget_set_halign(self->revealer, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(self->revealer, GTK_ALIGN_START);
    gtk_widget_set_margin_top(self->revealer, 50);
    gtk_widget_set_parent(self->revealer, GTK_WIDGET(self));

    self->box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(self->box, "notification");
    gtk_widget_set_size_request(self->box, 320, -1);

    self->icon_img = gtk_image_new_from_icon_name("dialog-information-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(self->icon_img), 32);
    gtk_box_append(GTK_BOX(self->box), self->icon_img);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    self->title_lbl = gtk_label_new("");
    gtk_widget_set_halign(self->title_lbl, GTK_ALIGN_START);
    gtk_label_set_ellipsize(GTK_LABEL(self->title_lbl), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(vbox), self->title_lbl);

    self->body_lbl = gtk_label_new("");
    gtk_widget_add_css_class(self->body_lbl, "dim-label");
    gtk_widget_set_halign(self->body_lbl, GTK_ALIGN_START);
    gtk_label_set_ellipsize(GTK_LABEL(self->body_lbl), PANGO_ELLIPSIZE_END);
    gtk_label_set_lines(GTK_LABEL(self->body_lbl), 2);
    gtk_box_append(GTK_BOX(vbox), self->body_lbl);
    gtk_box_append(GTK_BOX(self->box), vbox);

    gtk_revealer_set_child(GTK_REVEALER(self->revealer), self->box);

    GtkGestureClick *click = GTK_GESTURE_CLICK(gtk_gesture_click_new());
    g_signal_connect(click, "pressed", G_CALLBACK(on_clicked), self);
    gtk_widget_add_controller(self->box, GTK_EVENT_CONTROLLER(click));
}

static void wjz_notify_daemon_dispose(GObject *obj) {
    WjzNotifyDaemon *self = WJZ_NOTIFY_DAEMON(obj);
    if (self->hide_timer) { g_source_remove(self->hide_timer); self->hide_timer = 0; }
    GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(self));
    if (child) gtk_widget_unparent(child);
    G_OBJECT_CLASS(wjz_notify_daemon_parent_class)->dispose(obj);
}

static void wjz_notify_daemon_class_init(WjzNotifyDaemonClass *klass) {
    G_OBJECT_CLASS(klass)->dispose = wjz_notify_daemon_dispose;
}

WjzNotifyDaemon *wjz_notify_daemon_new(void) {
    return g_object_new(WJZ_TYPE_NOTIFY_DAEMON, NULL);
}

void wjz_notify_daemon_show(WjzNotifyDaemon *self, const char *title,
                             const char *body, const char *icon) {
    g_return_if_fail(WJZ_IS_NOTIFY_DAEMON(self));
    gtk_image_set_from_icon_name(GTK_IMAGE(self->icon_img),
        icon && icon[0] ? icon : "dialog-information-symbolic");
    gtk_label_set_text(GTK_LABEL(self->title_lbl), title ? title : "");
    gtk_label_set_text(GTK_LABEL(self->body_lbl), body ? body : "");
    gtk_revealer_set_reveal_child(GTK_REVEALER(self->revealer), TRUE);
    if (self->hide_timer) g_source_remove(self->hide_timer);
    self->hide_timer = g_timeout_add(4000, auto_hide, self);
}