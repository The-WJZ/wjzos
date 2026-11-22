/*
 * WJZOS Code Editor — 代码编辑器
 * 包名: The-wjz   开发者: The-wjz
 *
 * 可编辑已安装 App 的源代码（.wpk 包除外，因为 .wpk 是成品不可编辑）
 * 扫描 /opt/wpk/apps/ 下非 .wpk 来源的已安装应用，加载源文件列表
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include "../../shell/gtk-compat.h"
#include "../adw-compat.h"

#define APP_ID   "com.thewjz.code-editor"
#define WPK_APPS "/opt/wpk/apps"

/* ── 编辑器页面 ──────────────────────────────────────────── */

typedef struct {
    GtkWidget    *tab_label;
    GtkTextView  *view;
    char         *filepath;
    gboolean      modified;
    GtkWidget    *save_btn;
} EditorTab;

static void editor_tab_free(EditorTab *t) {
    g_free(t->filepath); g_free(t);
}

/* ── 应用上下文 ──────────────────────────────────────────── */

typedef struct {
    GtkWindow         *win;
    AdwViewStack      *stack;
    GtkListBox        *file_list;
    GtkLabel          *path_label;
    GtkLabel          *status_label;
    GPtrArray         *tabs;        /* EditorTab* */
    char              *current_app;
    char              *current_dir;
} EditorApp;

static EditorTab *find_tab(EditorApp *ed, const char *path);
static void save_tab(EditorApp *ed, EditorTab *tab);
static void open_file(EditorApp *ed, const char *path);
static void load_app_files(EditorApp *ed, const char *app_name);

static EditorTab *find_tab(EditorApp *ed, const char *path) {
    for (guint i = 0; i < ed->tabs->len; i++) {
        EditorTab *t = g_ptr_array_index(ed->tabs, i);
        if (g_strcmp0(t->filepath, path) == 0) return t;
    }
    return NULL;
}

/* ── 保存文件 ────────────────────────────────────────────── */

static void save_tab(EditorApp *ed, EditorTab *tab) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(tab->view);
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    char *text = gtk_text_buffer_get_text(buf, &start, &end, FALSE);

    FILE *f = fopen(tab->filepath, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
        tab->modified = FALSE;
        char *name = g_path_get_basename(tab->filepath);
        gtk_label_set_text(GTK_LABEL(tab->tab_label), name);
        g_free(name);
        char status[512];
        snprintf(status, sizeof(status), "已保存: %s", tab->filepath);
        gtk_label_set_text(ed->status_label, status);
    }
    g_free(text);
}

/* ── 递归扫描目录（非嵌套函数版） ────────────────────────── */

static void scan_dir_recursive(const char *d, int depth, GPtrArray *files) {
    if (depth > 5) return;
    DIR *dh = opendir(d);
    if (!dh) return;
    struct dirent *ent;
    while ((ent = readdir(dh)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char full[1024];
        snprintf(full, sizeof(full), "%s/%s", d, ent->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            scan_dir_recursive(full, depth + 1, files);
        } else if (S_ISREG(st.st_mode)) {
            g_ptr_array_add(files, g_strdup(full));
        }
    }
    closedir(dh);
}

/* ── 信号回调 ────────────────────────────────────────────── */

static void on_modified_changed(GtkTextBuffer *b, gpointer data) {
    EditorTab *t = data;
    if (gtk_text_buffer_get_modified(b)) {
        t->modified = TRUE;
        char *name = g_path_get_basename(t->filepath);
        char *star = g_strdup_printf("● %s", name);
        gtk_label_set_text(GTK_LABEL(t->tab_label), star);
        g_free(star); g_free(name);
    }
}

static void on_save_clicked(GtkButton *b, gpointer data) {
    EditorTab *t = data;
    EditorApp *e = g_object_get_data(G_OBJECT(b), "editor");
    save_tab(e, t);
}

static void on_row_activated_cb(AdwActionRow *r, gpointer data) {
    EditorApp *e = data;
    const char *path = adw_action_row_get_subtitle(r);
    open_file(e, path);
}

static void on_dropdown_changed(GtkDropDown *dd, GParamSpec *ps, gpointer data) {
    (void)ps;
    EditorApp *e = data;
    guint sel = gtk_drop_down_get_selected(dd);
    if (sel == GTK_INVALID_LIST_POSITION) return;
    GtkStringList *sl = GTK_STRING_LIST(gtk_drop_down_get_model(dd));
    const char *name = gtk_string_list_get_string(sl, sel);
    load_app_files(e, name);
}

/* ── 打开文件 ────────────────────────────────────────────── */

static void open_file(EditorApp *ed, const char *path) {
    EditorTab *existing = find_tab(ed, path);
    if (existing) {
        adw_view_stack_set_visible_child_name(ed->stack, path);
        return;
    }

    FILE *f = fopen(path, "r");
    if (!f) {
        gtk_label_set_text(ed->status_label, "无法打开文件");
        return;
    }
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    char *content = g_malloc(len + 1);
    fread(content, 1, len, f); content[len] = '\0';
    fclose(f);

    EditorTab *tab = g_new0(EditorTab, 1);
    tab->filepath = g_strdup(path);
    tab->modified = FALSE;

    tab->view = GTK_TEXT_VIEW(gtk_text_view_new());
    gtk_text_view_set_monospace(tab->view, TRUE);
    gtk_text_view_set_wrap_mode(tab->view, GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_top_margin(tab->view, 8);
    gtk_text_view_set_bottom_margin(tab->view, 8);
    gtk_text_view_set_left_margin(tab->view, 12);
    gtk_text_view_set_right_margin(tab->view, 12);
    /* tab width control not available in GTK 4.6 */

    GtkTextBuffer *buf = gtk_text_view_get_buffer(tab->view);
    gtk_text_buffer_set_text(buf, content, -1);
    g_free(content);

    g_signal_connect(buf, "modified-changed", G_CALLBACK(on_modified_changed), tab);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(tab->view));
    gtk_widget_set_vexpand(scroll, TRUE);

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(toolbar, 8);
    gtk_widget_set_margin_end(toolbar, 8);
    gtk_widget_set_margin_top(toolbar, 4);
    gtk_widget_set_margin_bottom(toolbar, 4);

    char *name = g_path_get_basename(path);
    tab->tab_label = GTK_LABEL(gtk_label_new(name));
    gtk_widget_add_css_class(GTK_WIDGET(tab->tab_label), "heading");
    gtk_label_set_xalign(tab->tab_label, 0);
    gtk_widget_set_hexpand(GTK_WIDGET(tab->tab_label), TRUE);
    gtk_box_append(GTK_BOX(toolbar), GTK_WIDGET(tab->tab_label));

    tab->save_btn = gtk_button_new_with_label("保存");
    gtk_widget_add_css_class(tab->save_btn, "suggested-action");
    g_signal_connect(tab->save_btn, "clicked",
                       G_CALLBACK(on_save_clicked), tab);
    gtk_box_append(GTK_BOX(toolbar), tab->save_btn);

    g_free(name);

    GtkWidget *page_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(page_box), toolbar);
    gtk_box_append(GTK_BOX(page_box), scroll);

    adw_view_stack_add_named(ed->stack, page_box, path);
    adw_view_stack_set_visible_child_name(ed->stack, path);

    g_ptr_array_add(ed->tabs, tab);

    g_object_set_data(G_OBJECT(tab->save_btn), "editor", ed);

    char status[512];
    snprintf(status, sizeof(status), "已打开: %s", path);
    gtk_label_set_text(ed->status_label, status);
}

/* ── 扫描应用源文件 ──────────────────────────────────────── */

static void load_app_files(EditorApp *ed, const char *app_name) {
    gtk_list_box_remove_all(ed->file_list);

    char dir[512];
    snprintf(dir, sizeof(dir), "%s/%s", WPK_APPS, app_name);
    g_free(ed->current_dir);
    ed->current_dir = g_strdup(dir);
    g_free(ed->current_app);
    ed->current_app = g_strdup(app_name);

    char path_label[512];
    snprintf(path_label, sizeof(path_label), "📁 %s", dir);
    gtk_label_set_text(ed->path_label, path_label);

    GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
    scan_dir_recursive(dir, 0, files);

    g_ptr_array_sort(files, (GCompareFunc)g_strcmp0);

    for (guint i = 0; i < files->len; i++) {
        const char *fp = g_ptr_array_index(files, i);
        const char *rel = fp + strlen(dir) + 1;

        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), rel);

        const char *icon = "text-x-generic-symbolic";
        if (g_str_has_suffix(rel, ".c") || g_str_has_suffix(rel, ".h"))
            icon = "text-x-c-symbolic";
        else if (g_str_has_suffix(rel, ".toml"))
            icon = "text-x-script-symbolic";
        else if (g_str_has_suffix(rel, ".desktop"))
            icon = "application-x-desktop-symbolic";
        else if (g_str_has_suffix(rel, ".sh"))
            icon = "text-x-script-symbolic";
        else if (g_str_has_suffix(rel, ".json"))
            icon = "text-x-generic-symbolic";
        adw_action_row_set_icon_name(ADW_ACTION_ROW(row), icon);

        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), fp);
        adw_action_row_set_activatable(ADW_ACTION_ROW(row), TRUE);

        g_signal_connect(row, "activated", G_CALLBACK(on_row_activated_cb), ed);

        gtk_list_box_append(ed->file_list, row);
    }

    g_ptr_array_unref(files);
}

/* ── 激活 ────────────────────────────────────────────────── */

static void activate(GtkApplication *gapp, gpointer user_data) {
    EditorApp *ed = g_new0(EditorApp, 1);
    ed->tabs = g_ptr_array_new_with_free_func((GDestroyNotify)editor_tab_free);

    GtkWidget *header = adw_header_bar_new();
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header),
                                    GTK_WIDGET(adw_window_title_new("代码编辑器", "编辑 App 源代码")));

    ed->path_label = GTK_LABEL(gtk_label_new("选择一个应用"));
    gtk_widget_add_css_class(GTK_WIDGET(ed->path_label), "dim-label");
    gtk_label_set_xalign(ed->path_label, 0);
    gtk_widget_set_margin_start(GTK_WIDGET(ed->path_label), 8);
    gtk_widget_set_margin_top(GTK_WIDGET(ed->path_label), 8);

    ed->file_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_set_vexpand(GTK_WIDGET(ed->file_list), TRUE);

    GtkWidget *app_dropdown_label = gtk_label_new("应用:");
    gtk_widget_set_margin_start(app_dropdown_label, 8);
    gtk_widget_set_margin_top(app_dropdown_label, 8);

    GtkStringList *app_list = gtk_string_list_new(NULL);
    DIR *dir = opendir(WPK_APPS);
    if (dir) {
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char manifest[512];
            snprintf(manifest, sizeof(manifest), "%s/%s/manifest.toml", WPK_APPS, ent->d_name);
            if (access(manifest, F_OK) != 0) continue;
            if (strstr(ent->d_name, "settings") || strstr(ent->d_name, "store")) continue;
            gtk_string_list_append(app_list, ent->d_name);
        }
        closedir(dir);
    }

    GtkWidget *app_dd = gtk_drop_down_new(G_LIST_MODEL(app_list), NULL);
    gtk_widget_set_margin_start(app_dd, 8);
    gtk_widget_set_margin_end(app_dd, 8);
    gtk_widget_set_margin_top(app_dd, 4);

    g_signal_connect(app_dd, "notify::selected", G_CALLBACK(on_dropdown_changed), ed);

    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(left), app_dropdown_label);
    gtk_box_append(GTK_BOX(left), app_dd);
    gtk_box_append(GTK_BOX(left), GTK_WIDGET(ed->path_label));

    GtkWidget *left_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(left_scroll), GTK_WIDGET(ed->file_list));
    gtk_widget_set_vexpand(left_scroll, TRUE);
    gtk_box_append(GTK_BOX(left), left_scroll);
    gtk_widget_set_size_request(left, 260, -1);

    ed->stack = ADW_VIEW_STACK(adw_view_stack_new());
    gtk_widget_set_hexpand(GTK_WIDGET(ed->stack), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(ed->stack), TRUE);

    GtkWidget *welcome = gtk_label_new("← 选择应用和文件开始编辑");
    gtk_widget_add_css_class(welcome, "dim-label");
    gtk_widget_set_vexpand(welcome, TRUE);
    adw_view_stack_add_named(ed->stack, welcome, "welcome");
    adw_view_stack_set_visible_child_name(ed->stack, "welcome");

    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(paned), left);
    gtk_paned_set_end_child(GTK_PANED(paned), GTK_WIDGET(ed->stack));
    gtk_paned_set_shrink_start_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_resize_start_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_position(GTK_PANED(paned), 260);
    gtk_widget_set_vexpand(paned, TRUE);

    ed->status_label = GTK_LABEL(gtk_label_new("就绪"));
    gtk_widget_add_css_class(GTK_WIDGET(ed->status_label), "dim-label");
    gtk_widget_set_margin_start(GTK_WIDGET(ed->status_label), 12);
    gtk_widget_set_margin_end(GTK_WIDGET(ed->status_label), 12);
    gtk_widget_set_margin_top(GTK_WIDGET(ed->status_label), 4);
    gtk_widget_set_margin_bottom(GTK_WIDGET(ed->status_label), 4);

    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(content), header);
    gtk_box_append(GTK_BOX(content), paned);
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(ed->status_label));

    ed->win = GTK_WINDOW(adw_application_window_new(gapp));
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(ed->win), content);
    gtk_window_set_title(ed->win, "代码编辑器");
    gtk_window_set_default_size(ed->win, 900, 640);
    gtk_window_present(ed->win);
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
