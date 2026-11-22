/*
 * WJZOS 文件归档器 — 7-Zip 压缩与解压
 * 支持: 7z, zip, tar.gz, tar.xz, tar.bz2, rar, gz, xz, bz2
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <dirent.h>
#include "../../shell/gtk-compat.h"
#include "../adw-compat.h"

#define APP_ID "com.thewjz.file-archiver"

/* ── 格式定义 ──────────────────────────────────────────── */

typedef struct {
    const char *ext;
    const char *label;
    const char *cmd;
    bool is_tar;
} ArchiveFormat;

static const ArchiveFormat FORMATS[] = {
    {".7z",      "7z",          "7z a -t7z -mx=9 '%s' '%s'",                false},
    {".zip",     "ZIP",         "zip -r '%s' '%s'",                          false},
    {".tar.gz",  "tar.gz",      "tar czf '%s' -C '%s' .",                   true},
    {".tar.xz",  "tar.xz",      "tar cJf '%s' -C '%s' .",                   true},
    {".tar.bz2", "tar.bz2",     "tar cjf '%s' -C '%s' .",                   true},
    {".tar",     "tar",         "tar cf '%s' -C '%s' .",                     true},
    {".gz",      "gzip",        "gzip -k '%s'",                              false},
    {".xz",      "xz",          "xz -k '%s'",                                false},
    {".bz2",     "bzip2",       "bzip2 -k '%s'",                             false},
    {NULL, NULL, NULL, false}
};

static const char *get_file_icon(const char *path) {
    if (!path) return "text-x-generic-symbolic";
    const char *ext = strrchr(path, '.');
    if (!ext) return "text-x-generic-symbolic";
    if (strcasecmp(ext, ".7z") == 0 || strcasecmp(ext, ".zip") == 0 ||
        strcasecmp(ext, ".rar") == 0) return "package-x-generic-symbolic";
    if (strstr(path, ".tar")) return "package-x-generic-symbolic";
    if (strcasecmp(ext, ".gz") == 0 || strcasecmp(ext, ".xz") == 0 ||
        strcasecmp(ext, ".bz2") == 0) return "package-x-generic-symbolic";
    return "text-x-generic-symbolic";
}

/* ── 工具函数 ──────────────────────────────────────────── */

static char *get_basename(const char *path) {
    const char *base = strrchr(path, '/');
    return g_strdup(base ? base + 1 : path);
}

static char *get_dirname(const char *path) {
    const char *base = strrchr(path, '/');
    if (!base) return g_strdup(".");
    return g_strndup(path, base - path);
}

static char *human_size(off_t size) {
    if (size < 1024) return g_strdup_printf("%lld B", (long long)size);
    if (size < 1024*1024) return g_strdup_printf("%.1f KB", size/1024.0);
    if (size < 1024*1024*1024) return g_strdup_printf("%.1f MB", size/(1024.0*1024));
    return g_strdup_printf("%.2f GB", size/(1024.0*1024*1024));
}

/* ── 压缩功能 ──────────────────────────────────────────── */

typedef struct {
    GtkWidget  *window;
    GtkWidget  *progress_bar;
    GtkWidget  *status_label;
    GtkWidget  *cancel_btn;
    GPid        child_pid;
    guint       watch_id;
    char       *output_path;
} CompressOp;

static void compress_cleanup(CompressOp *op) {
    if (op->watch_id) g_source_remove(op->watch_id);
    if (op->child_pid) { kill(op->child_pid, SIGTERM); g_spawn_close_pid(op->child_pid); }
    g_free(op->output_path);
    g_free(op);
}

static void on_compress_complete(GPid pid, gint status, gpointer data) {
    (void)pid;
    CompressOp *op = data;
    op->child_pid = 0; op->watch_id = 0;

    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        gtk_label_set_text(GTK_LABEL(op->status_label), "✓ 压缩完成");
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(op->progress_bar), 1.0);

        struct stat st;
        if (stat(op->output_path, &st) == 0) {
            char *sz = human_size(st.st_size);
            char *name = get_basename(op->output_path);
            char *msg = g_strdup_printf("✓ %s (%s)", name, sz);
            gtk_label_set_text(GTK_LABEL(op->status_label), msg);
            g_free(msg); g_free(name); g_free(sz);
        }
    } else {
        gtk_label_set_text(GTK_LABEL(op->status_label), "✗ 压缩失败");
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(op->progress_bar), 0);
    }
    gtk_widget_set_sensitive(op->cancel_btn, FALSE);
    compress_cleanup(op);
}

static void on_cancel_compress(GtkButton *btn, gpointer data) {
    (void)btn;
    CompressOp *op = data;
    if (op->child_pid) kill(op->child_pid, SIGTERM);
}

static gboolean compress_pulse_cb(gpointer data) {
    CompressOp *o = data;
    if (o->child_pid) { gtk_progress_bar_pulse(GTK_PROGRESS_BAR(o->progress_bar)); return TRUE; }
    return FALSE;
}

static void do_compress(GtkWindow *parent, const char *input_path,
                         int format_idx, const char *output_path);

static void do_compress(GtkWindow *parent, const char *input_path,
                         int format_idx, const char *output_path) {
    const ArchiveFormat *fmt = &FORMATS[format_idx];

    char *cmd = NULL;
    if (fmt->is_tar) {
        struct stat st;
        char *dir = (stat(input_path, &st) == 0 && S_ISDIR(st.st_mode))
                    ? g_strdup(input_path) : get_dirname(input_path);
        cmd = g_strdup_printf(fmt->cmd, output_path, dir);
        g_free(dir);
    } else {
        cmd = g_strdup_printf(fmt->cmd, output_path, input_path);
    }

    CompressOp *op = g_new0(CompressOp, 1);
    op->output_path = g_strdup(output_path);

    AdwDialog *dlg = adw_dialog_new();
    adw_dialog_set_title(dlg, "正在压缩");
    adw_dialog_set_content_width(dlg, 360);
    adw_dialog_set_can_close(dlg, FALSE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);

    char *name = get_basename(input_path);
    GtkWidget *label = gtk_label_new(NULL);
    char *markup = g_strdup_printf("正在压缩 <b>%s</b>\n格式: %s", name, fmt->label);
    gtk_label_set_markup(GTK_LABEL(label), markup);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    g_free(markup); g_free(name);
    gtk_box_append(GTK_BOX(box), label);

    op->progress_bar = gtk_progress_bar_new();
    gtk_progress_bar_set_pulse_step(GTK_PROGRESS_BAR(op->progress_bar), 0.1);
    gtk_box_append(GTK_BOX(box), op->progress_bar);

    op->status_label = gtk_label_new("正在压缩…");
    gtk_widget_add_css_class(op->status_label, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(op->status_label), 0);
    gtk_box_append(GTK_BOX(box), op->status_label);

    op->cancel_btn = gtk_button_new_with_label("取消");
    gtk_widget_add_css_class(op->cancel_btn, "destructive-action");
    g_signal_connect(op->cancel_btn, "clicked", G_CALLBACK(on_cancel_compress), op);
    gtk_box_append(GTK_BOX(box), op->cancel_btn);

    adw_dialog_set_child(dlg, box);
    adw_dialog_present(dlg, GTK_WIDGET(parent));

    char *argv[] = {"sh", "-c", cmd, NULL};
    GError *err = NULL;
    if (g_spawn_async(NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD |
                      G_SPAWN_SEARCH_PATH, NULL, NULL, &op->child_pid, &err)) {
        op->watch_id = g_child_watch_add(op->child_pid, on_compress_complete, op);
        gtk_progress_bar_pulse(GTK_PROGRESS_BAR(op->progress_bar));
        g_timeout_add(200, compress_pulse_cb, op);
    } else {
        gtk_label_set_text(GTK_LABEL(op->status_label), err->message);
        g_error_free(err);
        gtk_widget_set_sensitive(op->cancel_btn, FALSE);
    }
    g_free(cmd);
}

/* ── 解压功能 ──────────────────────────────────────────── */

typedef struct {
    GtkWidget  *window;
    GtkWidget  *progress_bar;
    GtkWidget  *status_label;
    GtkWidget  *cancel_btn;
    GPid        child_pid;
    guint       watch_id;
    char       *extract_dir;
} ExtractOp;

static void extract_cleanup(ExtractOp *op) {
    if (op->watch_id) g_source_remove(op->watch_id);
    if (op->child_pid) { kill(op->child_pid, SIGTERM); g_spawn_close_pid(op->child_pid); }
    g_free(op->extract_dir);
    g_free(op);
}

static void on_extract_complete(GPid pid, gint status, gpointer data) {
    (void)pid;
    ExtractOp *op = data;
    op->child_pid = 0; op->watch_id = 0;

    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        char *msg = g_strdup_printf("✓ 已解压到 %s", op->extract_dir);
        gtk_label_set_text(GTK_LABEL(op->status_label), msg);
        g_free(msg);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(op->progress_bar), 1.0);
    } else {
        gtk_label_set_text(GTK_LABEL(op->status_label), "✗ 解压失败");
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(op->progress_bar), 0);
    }
    gtk_widget_set_sensitive(op->cancel_btn, FALSE);
    extract_cleanup(op);
}

static void on_cancel_extract(GtkButton *btn, gpointer data) {
    (void)btn;
    ExtractOp *op = data;
    if (op->child_pid) kill(op->child_pid, SIGTERM);
}

static gboolean extract_pulse_cb(gpointer data) {
    ExtractOp *o = data;
    if (o->child_pid) { gtk_progress_bar_pulse(GTK_PROGRESS_BAR(o->progress_bar)); return TRUE; }
    return FALSE;
}

static void do_extract(GtkWindow *parent, const char *archive_path, const char *dest);

static void do_extract(GtkWindow *parent, const char *archive_path, const char *dest) {
    const char *ext = strrchr(archive_path, '.');
    char *cmd = NULL;

    if (strstr(archive_path, ".tar.gz") || strstr(archive_path, ".tgz"))
        cmd = g_strdup_printf("tar xzf '%s' -C '%s'", archive_path, dest);
    else if (strstr(archive_path, ".tar.xz") || strstr(archive_path, ".txz"))
        cmd = g_strdup_printf("tar xJf '%s' -C '%s'", archive_path, dest);
    else if (strstr(archive_path, ".tar.bz2"))
        cmd = g_strdup_printf("tar xjf '%s' -C '%s'", archive_path, dest);
    else if (strstr(archive_path, ".tar"))
        cmd = g_strdup_printf("tar xf '%s' -C '%s'", archive_path, dest);
    else if (ext && strcasecmp(ext, ".7z") == 0)
        cmd = g_strdup_printf("7z x -y -o'%s' '%s'", dest, archive_path);
    else if (ext && strcasecmp(ext, ".zip") == 0)
        cmd = g_strdup_printf("unzip -o '%s' -d '%s'", archive_path, dest);
    else if (ext && strcasecmp(ext, ".rar") == 0)
        cmd = g_strdup_printf("unrar x -o+ '%s' '%s'", archive_path, dest);
    else
        cmd = g_strdup_printf("7z x -y -o'%s' '%s'", dest, archive_path);

    ExtractOp *op = g_new0(ExtractOp, 1);
    op->extract_dir = g_strdup(dest);

    AdwDialog *dlg = adw_dialog_new();
    adw_dialog_set_title(dlg, "正在解压");
    adw_dialog_set_content_width(dlg, 360);
    adw_dialog_set_can_close(dlg, FALSE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);

    char *name = get_basename(archive_path);
    GtkWidget *label = gtk_label_new(NULL);
    char *markup = g_strdup_printf("正在解压 <b>%s</b>", name);
    gtk_label_set_markup(GTK_LABEL(label), markup);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    g_free(markup); g_free(name);
    gtk_box_append(GTK_BOX(box), label);

    op->progress_bar = gtk_progress_bar_new();
    gtk_progress_bar_set_pulse_step(GTK_PROGRESS_BAR(op->progress_bar), 0.1);
    gtk_box_append(GTK_BOX(box), op->progress_bar);

    op->status_label = gtk_label_new("正在解压…");
    gtk_widget_add_css_class(op->status_label, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(op->status_label), 0);
    gtk_box_append(GTK_BOX(box), op->status_label);

    op->cancel_btn = gtk_button_new_with_label("取消");
    gtk_widget_add_css_class(op->cancel_btn, "destructive-action");
    g_signal_connect(op->cancel_btn, "clicked", G_CALLBACK(on_cancel_extract), op);
    gtk_box_append(GTK_BOX(box), op->cancel_btn);

    adw_dialog_set_child(dlg, box);
    adw_dialog_present(dlg, GTK_WIDGET(parent));

    char *argv[] = {"sh", "-c", cmd, NULL};
    GError *err = NULL;
    if (g_spawn_async(NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD |
                      G_SPAWN_SEARCH_PATH, NULL, NULL, &op->child_pid, &err)) {
        op->watch_id = g_child_watch_add(op->child_pid, on_extract_complete, op);
        g_timeout_add(200, extract_pulse_cb, op);
    } else {
        gtk_label_set_text(GTK_LABEL(op->status_label), err->message);
        g_error_free(err);
        gtk_widget_set_sensitive(op->cancel_btn, FALSE);
    }
    g_free(cmd);
}

/* ── 格式选择对话框 ────────────────────────────────────── */

typedef struct {
    GtkWindow *parent;
    char      *input_path;
    int        selected_fmt;
    GtkWidget *format_drop;
    GtkWidget *name_entry;
} CompressDialog;

static void on_compress_confirm(GtkButton *btn, gpointer data) {
    CompressDialog *cd = data;
    int sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(cd->format_drop));
    if (sel == GTK_INVALID_LIST_POSITION) return;

    const char *name = gtk_editable_get_text(GTK_EDITABLE(cd->name_entry));
    if (!name || !*name) name = "archive";

    const ArchiveFormat *fmt = &FORMATS[sel];
    char *dir = get_dirname(cd->input_path);
    char *output = g_strdup_printf("%s/%s%s", dir, name, fmt->ext);
    g_free(dir);

    AdwDialog *dlg = ADW_DIALOG(gtk_widget_get_ancestor(GTK_WIDGET(btn), ADW_TYPE_DIALOG));
    if (dlg) adw_dialog_close(dlg);

    do_compress(cd->parent, cd->input_path, sel, output);
    g_free(output);
    g_free(cd->input_path);
    g_free(cd);
}

static void show_compress_dialog(GtkWindow *parent, const char *input_path) {
    CompressDialog *cd = g_new0(CompressDialog, 1);
    cd->parent = parent;
    cd->input_path = g_strdup(input_path);
    cd->selected_fmt = 0;

    AdwDialog *dlg = adw_dialog_new();
    adw_dialog_set_title(dlg, "压缩文件");
    adw_dialog_set_content_width(dlg, 360);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);

    char *base = get_basename(input_path);
    GtkWidget *name_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(name_row), "文件名");
    cd->name_entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(cd->name_entry), base);
    adw_action_row_add_suffix(ADW_ACTION_ROW(name_row), cd->name_entry);
    gtk_box_append(GTK_BOX(box), name_row);
    g_free(base);

    GtkStringList *fmt_list = gtk_string_list_new(NULL);
    for (int i = 0; FORMATS[i].ext; i++)
        gtk_string_list_append(fmt_list, FORMATS[i].label);

    GtkWidget *fmt_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(fmt_row), "压缩格式");
    cd->format_drop = gtk_drop_down_new(G_LIST_MODEL(fmt_list), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(cd->format_drop), 0);
    adw_action_row_add_suffix(ADW_ACTION_ROW(fmt_row), cd->format_drop);
    gtk_box_append(GTK_BOX(box), fmt_row);

    GtkWidget *info = gtk_label_new("7z 格式压缩比最高，ZIP 兼容性最好");
    gtk_widget_add_css_class(info, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(info), 0);
    gtk_box_append(GTK_BOX(box), info);

    GtkWidget *btn = gtk_button_new_with_label("开始压缩");
    gtk_widget_add_css_class(btn, "suggested-action");
    gtk_widget_set_margin_top(btn, 8);
    g_signal_connect(btn, "clicked", G_CALLBACK(on_compress_confirm), cd);
    gtk_box_append(GTK_BOX(box), btn);

    adw_dialog_set_child(dlg, box);
    adw_dialog_present(dlg, GTK_WIDGET(parent));
}

/* ── 主界面 ────────────────────────────────────────────── */

typedef struct {
    AdwApplication *app;
    GtkWidget      *window;
    GtkWidget      *file_list;
    GtkWidget      *path_label;
    GListStore     *file_store;
    char           *current_dir;
} AppState;

static AppState g_app = {0};

typedef struct {
    char *name;
    char *path;
    char *size_str;
    char *icon;
    bool  is_dir;
} FileItem;

static gpointer file_item_copy(gpointer src) {
    FileItem *o = src, *n = g_new0(FileItem, 1);
    n->name = g_strdup(o->name);
    n->path = g_strdup(o->path);
    n->size_str = g_strdup(o->size_str);
    n->icon = g_strdup(o->icon);
    n->is_dir = o->is_dir;
    return n;
}

static void file_item_free(gpointer ptr) {
    FileItem *f = ptr;
    g_free(f->name); g_free(f->path);
    g_free(f->size_str); g_free(f->icon);
    g_free(f);
}

static GType file_item_get_type(void);
G_DEFINE_BOXED_TYPE(FileItem, file_item, file_item_copy, file_item_free)

static void refresh_file_list(void) {
    GtkListBox *box = GTK_LIST_BOX(g_app.file_list);
    gtk_list_box_remove_all(box);
    for (guint i = 0; i < g_list_model_get_n_items(g_app.file_store); i++) {
        FileItem *fi = g_list_model_get_item(g_app.file_store, i);
        GtkWidget *r = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(r), fi->name);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(r), fi->size_str);
        adw_action_row_set_icon_name(ADW_ACTION_ROW(r), fi->icon);
        adw_action_row_set_activatable(ADW_ACTION_ROW(r), fi->is_dir);
        gtk_list_box_append(box, r);
    }
}

static void load_directory(AppState *app, const char *dir) {
    g_free(app->current_dir);
    app->current_dir = g_strdup(dir);
    gtk_label_set_text(GTK_LABEL(app->path_label), dir);

    g_list_store_remove_all(app->file_store);

    DIR *d = opendir(dir);
    if (!d) return;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.' && ent->d_name[1] == '\0') continue;
        if (ent->d_name[0] == '.' && ent->d_name[1] == '.' &&
            ent->d_name[2] == '\0') continue;

        char *path = g_strdup_printf("%s/%s", dir, ent->d_name);
        struct stat st;
        if (stat(path, &st) != 0) { g_free(path); continue; }

        FileItem item = {0};
        item.name = g_strdup(ent->d_name);
        item.path = path;
        item.is_dir = S_ISDIR(st.st_mode);
        item.icon = item.is_dir ? "folder-symbolic" : get_file_icon(ent->d_name);
        item.size_str = item.is_dir ? g_strdup("文件夹") : human_size(st.st_size);

        g_list_store_append(app->file_store, &item);
        g_free(item.name); g_free(item.path);
        g_free(item.size_str); g_free(item.icon);
    }
    closedir(d);
}

static void on_file_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer ud) {
    (void)ud;
    int idx = gtk_list_box_row_get_index(row);
    if (idx < 0 || (guint)idx >= g_list_model_get_n_items(g_app.file_store)) return;
    FileItem *item = g_list_model_get_item(g_app.file_store, idx);
    if (item && item->is_dir) {
        load_directory(&g_app, item->path);
        refresh_file_list();
    }
}

static void on_back_clicked(GtkButton *btn, gpointer ud) {
    (void)ud;
    char *parent = get_dirname(g_app.current_dir);
    load_directory(&g_app, parent);
    g_free(parent);
    refresh_file_list();
}

static void compress_open_done(GObject *src, GAsyncResult *res, gpointer data);

static void on_compress_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    AppState *app = data;
    GtkFileDialog *fdlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(fdlg, "选择要压缩的文件或文件夹");
    gtk_file_dialog_set_modal(fdlg, TRUE);

    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "所有文件");
    gtk_file_filter_add_pattern(filter, "*");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(fdlg, G_LIST_MODEL(filters));

    gtk_file_dialog_open(fdlg, GTK_WINDOW(app->window), NULL,
        compress_open_done, app);
}

static void compress_open_done(GObject *src, GAsyncResult *res, gpointer data) {
    AppState *a = data;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (file) {
        char *path = g_file_get_path(file);
        show_compress_dialog(GTK_WINDOW(a->window), path);
        g_free(path);
        g_object_unref(file);
    }
}

static void extract_folder_done(GObject *src2, GAsyncResult *res2, gpointer data2) {
    char *path = data2;
    GFile *dir = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(src2), res2, NULL);
    if (dir) {
        char *dest = g_file_get_path(dir);
        do_extract(GTK_WINDOW(g_app.window), path, dest);
        g_free(dest);
        g_object_unref(dir);
    }
    g_free(path);
}

static void extract_open_done(GObject *src, GAsyncResult *res, gpointer data) {
    AppState *a = data;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (file) {
        char *path = g_file_get_path(file);
        GtkFileDialog *ddlg = gtk_file_dialog_new();
        gtk_file_dialog_set_title(ddlg, "选择解压目标");
        gtk_file_dialog_set_modal(ddlg, TRUE);
        gtk_file_dialog_select_folder(ddlg, GTK_WINDOW(a->window), NULL,
            extract_folder_done, path);
        g_object_unref(file);
    }
}

static void on_extract_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    AppState *app = data;
    GtkFileDialog *fdlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(fdlg, "选择要解压的归档文件");
    gtk_file_dialog_set_modal(fdlg, TRUE);

    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "归档文件");
    gtk_file_filter_add_pattern(filter, "*.7z");
    gtk_file_filter_add_pattern(filter, "*.zip");
    gtk_file_filter_add_pattern(filter, "*.tar*");
    gtk_file_filter_add_pattern(filter, "*.rar");
    gtk_file_filter_add_pattern(filter, "*.gz");
    gtk_file_filter_add_pattern(filter, "*.xz");
    gtk_file_filter_add_pattern(filter, "*.bz2");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(fdlg, G_LIST_MODEL(filters));

    gtk_file_dialog_open(fdlg, GTK_WINDOW(app->window), NULL,
        extract_open_done, app);
}

static void activate(GtkApplication *application, gpointer data) {
    (void)data;
    AdwApplication *app = ADW_APPLICATION(application);
    g_app.app = app;

    GtkWidget *window = adw_application_window_new(app);
    g_app.window = window;
    gtk_window_set_title(GTK_WINDOW(window), "文件归档器");
    gtk_window_set_default_size(GTK_WINDOW(window), 420, 560);

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(toolbar, 12);
    gtk_widget_set_margin_end(toolbar, 12);
    gtk_widget_set_margin_top(toolbar, 12);
    gtk_widget_set_margin_bottom(toolbar, 8);

    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title),
        "<span size='large' weight='bold'>📦 文件归档器</span>");
    gtk_widget_set_hexpand(title, TRUE);
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_box_append(GTK_BOX(toolbar), title);

    GtkWidget *compress_btn = gtk_button_new_with_label("压缩");
    gtk_widget_add_css_class(compress_btn, "suggested-action");
    g_signal_connect(compress_btn, "clicked", G_CALLBACK(on_compress_clicked), &g_app);
    gtk_box_append(GTK_BOX(toolbar), compress_btn);

    GtkWidget *extract_btn = gtk_button_new_with_label("解压");
    g_signal_connect(extract_btn, "clicked", G_CALLBACK(on_extract_clicked), &g_app);
    gtk_box_append(GTK_BOX(toolbar), extract_btn);

    GtkWidget *info = gtk_label_new("支持: 7z · zip · tar.gz · tar.xz · tar.bz2 · rar · gz · xz · bz2");
    gtk_widget_add_css_class(info, "dim-label");
    gtk_widget_set_margin_start(info, 12);
    gtk_widget_set_margin_bottom(info, 8);
    gtk_label_set_xalign(GTK_LABEL(info), 0);

    g_app.path_label = gtk_label_new("/");
    gtk_widget_add_css_class(g_app.path_label, "dim-label");
    gtk_widget_set_margin_start(g_app.path_label, 12);
    gtk_label_set_xalign(GTK_LABEL(g_app.path_label), 0);

    g_app.file_store = g_list_store_new(file_item_get_type());

    g_app.file_list = gtk_list_box_new();
    gtk_widget_set_vexpand(g_app.file_list, TRUE);
    gtk_widget_add_css_class(g_app.file_list, "boxed-list");
    gtk_widget_set_margin_start(g_app.file_list, 12);
    gtk_widget_set_margin_end(g_app.file_list, 12);

    const char *home = g_get_home_dir();
    if (!home) home = "/";
    load_directory(&g_app, home);
    refresh_file_list();

    g_signal_connect(g_app.file_list, "row-activated", G_CALLBACK(on_file_row_activated), NULL);

    GtkWidget *back_btn = gtk_button_new_with_label("返回上级");
    gtk_widget_set_margin_start(back_btn, 12);
    gtk_widget_set_margin_end(back_btn, 12);
    g_signal_connect(back_btn, "clicked", G_CALLBACK(on_back_clicked), NULL);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), g_app.file_list);

    GtkWidget *main_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(main_box), toolbar);
    gtk_box_append(GTK_BOX(main_box), info);
    gtk_box_append(GTK_BOX(main_box), g_app.path_label);
    gtk_box_append(GTK_BOX(main_box), back_btn);
    gtk_box_append(GTK_BOX(main_box), scroll);

    adw_application_window_set_content(ADW_APPLICATION_WINDOW(window), main_box);
    gtk_window_present(GTK_WINDOW(window));
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
