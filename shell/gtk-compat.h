#ifndef WJZ_GTK_COMPAT_H
#define WJZ_GTK_COMPAT_H

#include <gtk/gtk.h>
#include <cairo.h>

#if !GTK_CHECK_VERSION(4,12,0)
#define gtk_css_provider_load_from_string(css, str) \
    gtk_css_provider_load_from_data(css, str, -1)
#endif

#if !GTK_CHECK_VERSION(4,10,0)

/* GtkFileDialog compat (maps to GtkFileChooserNative) */
typedef GtkFileChooserNative GtkFileDialog;
#define gtk_file_dialog_new() \
    gtk_file_chooser_native_new("选择文件", NULL, GTK_FILE_CHOOSER_ACTION_OPEN, "选择", "取消")
static inline void gtk_file_dialog_set_title(GtkFileDialog *d, const char *t) { (void)d; (void)t; }
static inline void gtk_file_dialog_set_modal(GtkFileDialog *d, gboolean m) { (void)d; (void)m; }
static inline void gtk_file_dialog_set_filters(GtkFileDialog *d, GListModel *f) { (void)d; (void)f; }
static inline void gtk_file_dialog_open(GtkFileDialog *d, GtkWindow *p, GCancellable *c, GAsyncReadyCallback cb, gpointer data) {
    (void)d; (void)p; (void)c; (void)cb; (void)data;
}
static inline GFile *gtk_file_dialog_open_finish(GtkFileDialog *d, GAsyncResult *r, GError **e) {
    (void)d; (void)r; (void)e; return NULL;
}
static inline void gtk_file_dialog_select_folder(GtkFileDialog *d, GtkWindow *p, GCancellable *c, GAsyncReadyCallback cb, gpointer data) {
    (void)d; (void)p; (void)c; (void)cb; (void)data;
}
static inline GFile *gtk_file_dialog_select_folder_finish(GtkFileDialog *d, GAsyncResult *r, GError **e) {
    (void)d; (void)r; (void)e; return NULL;
}

static inline void gtk_flow_box_remove_all(GtkFlowBox *box) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(GTK_WIDGET(box))))
        gtk_flow_box_remove(box, GTK_FLOW_BOX_CHILD(child));
}

static inline void gtk_list_box_remove_all(GtkListBox *box) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(GTK_WIDGET(box))))
        gtk_list_box_remove(box, GTK_LIST_BOX_ROW(child));
}

static inline void gtk_widget_set_max_content_height(GtkWidget *w, int h) {
    (void)w; (void)h;
}

static inline void gtk_search_entry_set_placeholder_text(GtkSearchEntry *entry, const char *text) {
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), text);
}

static inline void gtk_popover_set_parent(GtkPopover *popover, GtkWidget *parent) {
    gtk_widget_set_parent(GTK_WIDGET(popover), parent);
}

#endif /* !GTK_CHECK_VERSION(4,10,0) */

#if !defined(cairo_rounded_rectangle)
static inline void cairo_rounded_rectangle(cairo_t *cr, double x, double y,
                                            double w, double h, double r) {
    cairo_move_to(cr, x + r, y);
    cairo_line_to(cr, x + w - r, y);
    cairo_arc(cr, x + w - r, y + r, r, -G_PI_2, 0);
    cairo_line_to(cr, x + w, y + h - r);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI_2);
    cairo_line_to(cr, x + r, y + h);
    cairo_arc(cr, x + r, y + h - r, r, G_PI_2, G_PI);
    cairo_line_to(cr, x, y + r);
    cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI_2);
    cairo_close_path(cr);
}
#endif

#endif
