#include "notification-center.h"
#include "gtk-compat.h"
#include <string.h>
#include <time.h>

struct _WjzNotificationCenter {
    GtkWidget   parent;
    GtkWidget  *vbox;
    GtkWidget  *header;
    GtkListBox *list;
    GtkWidget  *empty_box;
    GPtrArray  *entries;
};

G_DEFINE_TYPE(WjzNotificationCenter, wjz_notification_center, GTK_TYPE_WIDGET)

static void rebuild_list(WjzNotificationCenter *self) {
    gtk_list_box_remove_all(self->list);
    gtk_widget_set_visible(self->empty_box, self->entries->len == 0);

    for (guint i = 0; i < self->entries->len; i++) {
        WjzNotifEntry *e = g_ptr_array_index(self->entries, i);

        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_widget_add_css_class(card, "notify-card");

        GtkWidget *icon = gtk_image_new_from_icon_name(
            e->icon && e->icon[0] ? e->icon : "dialog-information-symbolic");
        gtk_image_set_pixel_size(GTK_IMAGE(icon), 28);
        gtk_widget_set_valign(icon, GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(card), icon);

        GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(vbox, TRUE);

        GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *app = gtk_label_new(e->app_name);
        gtk_widget_add_css_class(app, "notify-app-name");
        gtk_widget_set_halign(app, GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(hdr), app);

        GtkWidget *time_lbl = gtk_label_new(e->time_str);
        gtk_widget_add_css_class(time_lbl, "notify-time-label");
        gtk_widget_set_hexpand(time_lbl, TRUE);
        gtk_widget_set_halign(time_lbl, GTK_ALIGN_END);
        gtk_box_append(GTK_BOX(hdr), time_lbl);
        gtk_box_append(GTK_BOX(vbox), hdr);

        GtkWidget *title = gtk_label_new(e->title);
        gtk_widget_add_css_class(title, "notify-title-label");
        gtk_widget_set_halign(title, GTK_ALIGN_START);
        gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
        gtk_box_append(GTK_BOX(vbox), title);

        GtkWidget *body = gtk_label_new(e->body);
        gtk_widget_add_css_class(body, "notify-body-label");
        gtk_widget_set_halign(body, GTK_ALIGN_START);
        gtk_label_set_ellipsize(GTK_LABEL(body), PANGO_ELLIPSIZE_END);
        gtk_label_set_lines(GTK_LABEL(body), 2);
        gtk_box_append(GTK_BOX(vbox), body);

        gtk_box_append(GTK_BOX(card), vbox);

        GtkWidget *close = gtk_button_new_from_icon_name("window-close-symbolic");
        gtk_widget_add_css_class(close, "notify-dismiss-btn");
        gtk_widget_set_valign(close, GTK_ALIGN_START);
        g_object_set_data(G_OBJECT(close), "idx", GUINT_TO_POINTER(i));
        gtk_box_append(GTK_BOX(card), close);

        gtk_list_box_append(self->list, card);
    }
}

static void on_clear(GtkButton *b, gpointer d) {
    WjzNotificationCenter *self = d;
    for (guint i = 0; i < self->entries->len; i++) {
        WjzNotifEntry *e = g_ptr_array_index(self->entries, i);
        g_free(e->app_name); g_free(e->title); g_free(e->body);
        g_free(e->icon); g_free(e->time_str); g_free(e);
    }
    g_ptr_array_set_size(self->entries, 0);
    rebuild_list(self);
}

static void on_dismiss(GtkButton *b, gpointer d) {
    WjzNotificationCenter *self = d;
    guint idx = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(b), "idx"));
    if (idx < self->entries->len) {
        WjzNotifEntry *e = g_ptr_array_index(self->entries, idx);
        g_free(e->app_name); g_free(e->title); g_free(e->body);
        g_free(e->icon); g_free(e->time_str); g_free(e);
        g_ptr_array_remove_index(self->entries, idx);
        rebuild_list(self);
    }
}

static void wjz_notification_center_init(WjzNotificationCenter *self) {
    self->entries = g_ptr_array_new();

    self->vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(self->vbox, "notify-center");
    gtk_widget_set_size_request(self->vbox, 380, -1);
    gtk_widget_set_parent(self->vbox, GTK_WIDGET(self));

    /* Header */
    self->header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(self->header, 16);
    gtk_widget_set_margin_end(self->header, 12);
    gtk_widget_set_margin_top(self->header, 12);
    gtk_widget_set_margin_bottom(self->header, 8);

    GtkWidget *hdr_title = gtk_label_new("通知");
    gtk_widget_add_css_class(hdr_title, "nc-header-title");
    gtk_widget_set_halign(hdr_title, GTK_ALIGN_START);
    gtk_widget_set_hexpand(hdr_title, TRUE);
    gtk_box_append(GTK_BOX(self->header), hdr_title);

    GtkWidget *clear = gtk_button_new_with_label("清除全部");
    gtk_widget_add_css_class(clear, "nc-clear-btn");
    g_signal_connect(clear, "clicked", G_CALLBACK(on_clear), self);
    gtk_box_append(GTK_BOX(self->header), clear);
    gtk_box_append(GTK_BOX(self->vbox), self->header);

    GtkWidget *sep = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_size_request(sep, -1, 1);
    gtk_widget_add_css_class(sep, "nc-separator");
    gtk_box_append(GTK_BOX(self->vbox), sep);

    /* Empty state */
    self->empty_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_valign(self->empty_box, GTK_ALIGN_CENTER);
    gtk_widget_set_vexpand(self->empty_box, TRUE);

    GtkWidget *empty_icon = gtk_image_new_from_icon_name("notifications-disabled-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(empty_icon), 48);
    gtk_widget_add_css_class(empty_icon, "nc-empty-icon");
    gtk_box_append(GTK_BOX(self->empty_box), empty_icon);
    GtkWidget *empty_t = gtk_label_new("暂无通知");
    gtk_widget_add_css_class(empty_t, "nc-empty-title");
    gtk_box_append(GTK_BOX(self->empty_box), empty_t);
    GtkWidget *empty_s = gtk_label_new("新通知将显示在这里");
    gtk_widget_add_css_class(empty_s, "nc-empty-subtitle");
    gtk_box_append(GTK_BOX(self->empty_box), empty_s);
    gtk_box_append(GTK_BOX(self->vbox), self->empty_box);

    /* List */
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_widget_set_max_content_height(scroll, 600);
    self->list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_add_css_class(GTK_WIDGET(self->list), "nc-list");
    gtk_list_box_set_selection_mode(self->list, GTK_SELECTION_NONE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(self->list));
    gtk_box_append(GTK_BOX(self->vbox), scroll);
}

static void wjz_notification_center_dispose(GObject *obj) {
    WjzNotificationCenter *self = WJZ_NOTIFICATION_CENTER(obj);
    if (self->entries) {
        for (guint i = 0; i < self->entries->len; i++) {
            WjzNotifEntry *e = g_ptr_array_index(self->entries, i);
            g_free(e->app_name); g_free(e->title); g_free(e->body);
            g_free(e->icon); g_free(e->time_str); g_free(e);
        }
        g_ptr_array_free(self->entries, TRUE);
        self->entries = NULL;
    }
    GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(self));
    if (child) gtk_widget_unparent(child);
    G_OBJECT_CLASS(wjz_notification_center_parent_class)->dispose(obj);
}

static void wjz_notification_center_class_init(WjzNotificationCenterClass *klass) {
    G_OBJECT_CLASS(klass)->dispose = wjz_notification_center_dispose;
}

WjzNotificationCenter *wjz_notification_center_new(void) {
    return g_object_new(WJZ_TYPE_NOTIFICATION_CENTER, NULL);
}

void wjz_notification_center_add(WjzNotificationCenter *self, const char *app,
                                  const char *title, const char *body, const char *icon) {
    g_return_if_fail(WJZ_IS_NOTIFICATION_CENTER(self));
    WjzNotifEntry *e = g_new0(WjzNotifEntry, 1);
    e->app_name = g_strdup(app);
    e->title = g_strdup(title);
    e->body = g_strdup(body);
    e->icon = g_strdup(icon);
    time_t t = time(NULL); struct tm *tm = localtime(&t);
    char buf[16]; strftime(buf, sizeof(buf), "%H:%M", tm);
    e->time_str = g_strdup(buf);
    g_ptr_array_add(self->entries, e);
    rebuild_list(self);
}

void wjz_notification_center_toggle(WjzNotificationCenter *self) {
    rebuild_list(self);
}