/*
 * WJZOS Files — 文件管理器
 * 包名: The-wjz   开发者: The-wjz
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include <sys/stat.h>

#define APP_ID "com.thewjz.files"

typedef struct {
    GtkWindow     *win;
    GtkListView   *list_view;
    GtkLabel      *path_label;
    GtkLabel      *status_label;
    GtkListStore  *store;
    GString       *history[64];
    int            history_pos;
    int            history_len;
} FilesApp;

typedef struct {
    char   *name;
    char   *icon;
    char   *size_str;
    GFile  *file;
    gboolean is_dir;
} FileItem;

static void file_item_free(gpointer data) {
    FileItem *item = data;
    if (!item) return;
    g_free(item->name); g_free(item->icon); g_free(item->size_str);
    if (item->file) g_object_unref(item->file); g_free(item);
}

static FileItem *file_item_new(const char *name, const char *icon, const char *size,
                                GFile *file, gboolean is_dir) {
    FileItem *item = g_new0(FileItem, 1);
    item->name = g_strdup(name);
    item->icon = g_strdup(icon);
    item->size_str = g_strdup(size);
    item->file = g_object_ref(file);
    item->is_dir = is_dir;
    return item;
}

static GType file_item_get_type(void) {
    return G_TYPE_POINTER;
}

/* ── 文件列表填充 ────────────────────────────────────────── */

static void load_directory(FilesApp *app, GFile *dir);

/* ── 导航 ────────────────────────────────────────────────── */

static void navigate_to(FilesApp *app, GFile *dir) {
    if (app->history_pos < app->history_len - 1) {
        for (int i = app->history_pos + 1; i < app->history_len; i++)
            g_string_free(app->history[i], TRUE);
        app->history_len = app->history_pos + 1;
    }
    app->history[app->history_len++] = g_string_new(g_file_get_uri(dir));
    app->history_pos = app->history_len - 1;
    load_directory(app, dir);
}

/* ── liststore callback ──────────────────────────────────── */

static void on_sel_activate(GtkSelectionModel *m, guint pos, gpointer data) {
    FilesApp *a = data;
    FileItem *fi = g_list_model_get_item(G_LIST_MODEL(a->store), pos);
    if (fi && fi->is_dir) navigate_to(a, fi->file);
    if (fi) file_item_free(fi);
}

static void on_back_clicked(GtkButton *b, gpointer data) {
    (void)b;
    FilesApp *a = data;
    if (a->history_pos > 0) {
        a->history_pos--;
        GFile *dir = g_file_new_for_uri(a->history[a->history_pos]->str);
        load_directory(a, dir);
        g_object_unref(dir);
    }
}

static void on_home_clicked(GtkButton *b, gpointer data) {
    (void)b;
    FilesApp *a = data;
    GFile *home = g_file_new_for_path(g_get_home_dir());
    navigate_to(a, home);
    g_object_unref(home);
}

/* ── 列表项工厂 ──────────────────────────────────────────── */

static void setup_row(GtkSignalListItemFactory *f, GtkListItem *item, gpointer data) {
    (void)f; (void)data;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *icon = gtk_image_new();
    GtkWidget *name = gtk_label_new(NULL);
    GtkWidget *size = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_label_set_xalign(GTK_LABEL(size), 1);
    gtk_widget_set_hexpand(name, TRUE);
    gtk_box_append(GTK_BOX(box), icon);
    gtk_box_append(GTK_BOX(box), name);
    gtk_box_append(GTK_BOX(box), size);
    gtk_list_item_set_child(item, box);
}

static void bind_row(GtkSignalListItemFactory *f, GtkListItem *item, gpointer data) {
    (void)f; (void)data;
    GtkWidget *box = gtk_list_item_get_child(item);
    FileItem *fi = gtk_list_item_get_item(item);
    GtkWidget *icon = gtk_widget_get_first_child(box);
    GtkWidget *name = gtk_widget_get_next_sibling(icon);
    GtkWidget *size = gtk_widget_get_next_sibling(name);
    gtk_image_set_from_icon_name(GTK_IMAGE(icon), fi->icon);
    gtk_label_set_text(GTK_LABEL(name), fi->name);
    gtk_label_set_text(GTK_LABEL(size), fi->size_str);
    if (fi->is_dir) gtk_widget_add_css_class(icon, "folder-icon");
}

/* ── 激活 ────────────────────────────────────────────────── */

static void load_directory(FilesApp *app, GFile *dir) {
    g_list_store_remove_all(app->store);
    GError *err = NULL;
    GFileEnumerator *e = g_file_enumerate_children(dir,
        G_FILE_ATTRIBUTE_STANDARD_NAME "," G_FILE_ATTRIBUTE_STANDARD_ICON ","
        G_FILE_ATTRIBUTE_STANDARD_SIZE "," G_FILE_ATTRIBUTE_STANDARD_TYPE,
        G_FILE_QUERY_INFO_NONE, NULL, &err);
    if (!e) { if (err) g_clear_error(&err); return; }

    GFileInfo *info;
    while ((info = g_file_enumerator_next_file(e, NULL, NULL))) {
        const char *name = g_file_info_get_name(info);
        GIcon *gicon = g_file_info_get_icon(info);
        const char *icon_name = "text-x-generic-symbolic";
        if (G_IS_THEMED_ICON(gicon)) {
            const char * const *names = g_themed_icon_get_names(G_THEMED_ICON(gicon));
            if (names && names[0]) icon_name = names[0];
        }
        goffset sz = g_file_info_get_size(info);
        gboolean is_dir = (g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY);

        char size_str[64];
        if (is_dir)
            g_snprintf(size_str, sizeof(size_str), "--");
        else if (sz < 1024)
            g_snprintf(size_str, sizeof(size_str), "%ld B", (long)sz);
        else if (sz < 1024*1024)
            g_snprintf(size_str, sizeof(size_str), "%.1f KB", sz/1024.0);
        else
            g_snprintf(size_str, sizeof(size_str), "%.1f MB", sz/(1024.0*1024));

        GFile *child = g_file_enumerator_get_child(e, info);
        FileItem *item = file_item_new(name, icon_name, size_str, child, is_dir);
        g_list_store_append(app->store, item);
        file_item_free(item);
        g_object_unref(child);
        g_object_unref(info);
    }
    g_object_unref(e);

    /* 路径显示 */
    char *path = g_file_get_path(dir);
    if (path) {
        gtk_label_set_text(app->path_label, path);
        g_free(path);
    }
}

static void on_activate(GtkApplication *gapp, gpointer user_data) {
    (void)user_data;
    FilesApp *app = g_new0(FilesApp, 1);
    app->store = g_list_store_new(file_item_get_type());
    app->history_pos = -1;
    app->history_len = 0;

    GtkSelectionModel *sel = GTK_SELECTION_MODEL(gtk_single_selection_new(G_LIST_MODEL(app->store)));
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(setup_row), NULL);
    g_signal_connect(factory, "bind", G_CALLBACK(bind_row), NULL);
    app->list_view = GTK_LIST_VIEW(gtk_list_view_new(sel, factory));
    gtk_widget_set_vexpand(GTK_WIDGET(app->list_view), TRUE);

    g_signal_connect(sel, "activate", G_CALLBACK(on_sel_activate), app);

    GtkWidget *header = adw_header_bar_new();
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header),
                                    GTK_WIDGET(adw_window_title_new("文件", NULL)));

    GtkWidget *back_btn = gtk_button_new_from_icon_name("go-previous-symbolic");
    gtk_widget_set_tooltip_text(back_btn, "后退");
    g_signal_connect(back_btn, "clicked", G_CALLBACK(on_back_clicked), app);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), back_btn);

    GtkWidget *home_btn = gtk_button_new_from_icon_name("go-home-symbolic");
    gtk_widget_set_tooltip_text(home_btn, "主目录");
    g_signal_connect(home_btn, "clicked", G_CALLBACK(on_home_clicked), app);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), home_btn);

    app->path_label = GTK_LABEL(gtk_label_new("/"));
    gtk_label_set_ellipsize(app->path_label, PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(GTK_WIDGET(app->path_label), TRUE);

    app->status_label = GTK_LABEL(gtk_label_new(""));

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(app->list_view));

    GtkWidget *status_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(status_box, 12);
    gtk_widget_set_margin_end(status_box, 12);
    gtk_widget_set_margin_top(status_box, 4);
    gtk_widget_set_margin_bottom(status_box, 4);
    gtk_box_append(GTK_BOX(status_box), GTK_WIDGET(app->path_label));
    gtk_box_append(GTK_BOX(status_box), GTK_WIDGET(app->status_label));

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(box), header);
    gtk_box_append(GTK_BOX(box), scroll);
    gtk_box_append(GTK_BOX(box), status_box);

    app->win = GTK_WINDOW(adw_application_window_new(gapp));
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(app->win), box);
    gtk_window_set_title(app->win, "文件");
    gtk_window_set_default_size(app->win, 480, 640);

    GFile *home = g_file_new_for_path(g_get_home_dir());
    navigate_to(app, home);
    g_object_unref(home);

    gtk_window_present(app->win);
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
