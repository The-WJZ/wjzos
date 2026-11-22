#ifndef WJZ_ADW_COMPAT_H
#define WJZ_ADW_COMPAT_H

#include <adwaita.h>

#if !ADW_CHECK_VERSION(1,4,0)

/* ── AdwActionRow 1.4+ stubs ──────────────────────────── */

static inline void adw_action_row_set_activatable(AdwActionRow *row, gboolean activatable) {
    (void)row; (void)activatable;
}

/* ── AdwDialog compat (maps to GtkWindow) ──────────────── */

typedef GtkWindow   AdwDialog;
#define ADW_TYPE_DIALOG GTK_TYPE_WINDOW
#define ADW_DIALOG    GTK_WINDOW
#define ADW_IS_DIALOG(x) GTK_IS_WINDOW(x)

static inline AdwDialog *adw_dialog_new(void) {
    GtkWindow *w = GTK_WINDOW(gtk_window_new());
    gtk_window_set_modal(w, TRUE);
    return w;
}

static inline void adw_dialog_set_title(AdwDialog *dlg, const char *title) {
    gtk_window_set_title(dlg, title);
}

static inline void adw_dialog_set_child(AdwDialog *dlg, GtkWidget *child) {
    gtk_window_set_child(dlg, child);
}

static inline void adw_dialog_set_content_width(AdwDialog *dlg, int width) {
    gtk_window_set_default_size(dlg, width, -1);
}

static inline void adw_dialog_set_content_height(AdwDialog *dlg, int height) {
    gtk_window_set_default_size(dlg, -1, height);
}

static inline void adw_dialog_set_can_close(AdwDialog *dlg, gboolean can_close) {
    (void)dlg; (void)can_close;
}

static inline void adw_dialog_present(AdwDialog *dlg, GtkWidget *parent) {
    if (parent && GTK_IS_WINDOW(parent))
        gtk_window_set_transient_for(dlg, GTK_WINDOW(parent));
    gtk_window_present(dlg);
}

static inline void adw_dialog_close(AdwDialog *dlg) {
    gtk_window_close(dlg);
}

#endif /* !ADW_CHECK_VERSION(1,4,0) */

#if !ADW_CHECK_VERSION(1,2,0)

/* ── AdwMessageDialog compat (maps to GtkMessageDialog) ── */

#define AdwMessageDialog   GtkMessageDialog
#define ADW_MESSAGE_DIALOG GTK_MESSAGE_DIALOG
#define ADW_RESPONSE_DESTRUCTIVE 1

static inline GtkWidget *adw_message_dialog_new(GtkWindow *parent,
                                                const char *heading,
                                                const char *body) {
    (void)body;
    return gtk_message_dialog_new(parent,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_INFO, GTK_BUTTONS_NONE, "%s", heading ? heading : "");
}

static inline void adw_message_dialog_body(AdwMessageDialog *dlg, const char *body) {
    gtk_message_dialog_format_secondary_text(dlg, "%s", body ? body : "");
}

static inline void adw_message_dialog_add_response(AdwMessageDialog *dlg,
                                                    const char *id,
                                                    const char *label) {
    (void)id;
    gtk_dialog_add_button(GTK_DIALOG(dlg), label, 0);
}

static inline void adw_message_dialog_set_response_appearance(AdwMessageDialog *dlg,
                                                               const char *id,
                                                               int appearance) {
    (void)dlg; (void)id; (void)appearance;
}

static inline void adw_message_dialog_set_default_response(AdwMessageDialog *dlg,
                                                            const char *id) {
    (void)dlg; (void)id;
}

/* ── AdwToolbarView compat (maps to GtkBox) ──────────── */

typedef GtkBox AdwToolbarView;
#define ADW_TOOLBAR_VIEW GTK_BOX

static inline GtkWidget *adw_toolbar_view_new(void) {
    return gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
}

static inline void adw_toolbar_view_add_top(AdwToolbarView *view, GtkWidget *child) {
    gtk_box_prepend(GTK_BOX(view), child);
}

static inline void adw_toolbar_view_set_content(AdwToolbarView *view, GtkWidget *child) {
    gtk_box_append(GTK_BOX(view), child);
}

#endif /* !ADW_CHECK_VERSION(1,2,0) */

#endif /* WJZ_ADW_COMPAT_H */
