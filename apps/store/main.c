/*
 * WJZOS Store — 应用商店（系统内置）
 * 包名: The-wjz   开发者: The-wjz
 *
 * 列出可安装的 .wpk 包，点击"安装"调用 wpk install
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>

#if !GTK_CHECK_VERSION(4,10,0)
#define gtk_search_entry_set_placeholder_text(entry, text) \
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), text)
#endif
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

#define APP_ID "com.thewjz.store"
#define WPK_REPO "/usr/share/wjzos/store"   /* .wpk 仓库目录 */
#define WPK_BIN  "/usr/bin/wpk"

/* ── 应用条目 ────────────────────────────────────────────── */

typedef struct {
    char      *name;         /* 显示名 */
    char      *desc;         /* 描述 */
    char      *icon;         /* 图标名 */
    char      *pkg_name;     /* wpk 包名 */
    char      *version;
    char      *wpk_path;     /* .wpk 文件完整路径 */
    gboolean   installed;
} StoreEntry;

static void entry_free(StoreEntry *e) {
    g_free(e->name); g_free(e->desc); g_free(e->icon);
    g_free(e->pkg_name); g_free(e->version); g_free(e->wpk_path);
    g_free(e);
}

/* ── 扫描 .wpk 仓库 ─────────────────────────────────────── */

static GPtrArray *scan_repo(void) {
    GPtrArray *arr = g_ptr_array_new_with_free_func((GDestroyNotify)entry_free);

    /* 内置条目（系统已安装） */
    StoreEntry *settings = g_new0(StoreEntry, 1);
    settings->name = g_strdup("设置");
    settings->desc = g_strdup("系统设置 · 已内置");
    settings->icon = g_strdup("preferences-system-symbolic");
    settings->pkg_name = g_strdup("wjz-settings");
    settings->version = g_strdup("1.0.0");
    settings->installed = TRUE;
    g_ptr_array_add(arr, settings);

    StoreEntry *store = g_new0(StoreEntry, 1);
    store->name = g_strdup("应用商店");
    store->desc = g_strdup("应用商店 · 已内置");
    store->icon = g_strdup("system-software-install-symbolic");
    store->pkg_name = g_strdup("wjz-store");
    store->version = g_strdup("1.0.0");
    store->installed = TRUE;
    g_ptr_array_add(arr, store);

    /* 扫描 WPK_REPO 下的 .wpk 文件 */
    DIR *dir = opendir(WPK_REPO);
    if (!dir) return arr;

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (!g_str_has_suffix(ent->d_name, ".wpk")) continue;

        char path[512];
        snprintf(path, sizeof(path), "%s/%s", WPK_REPO, ent->d_name);

        /* 解析包名: wjz-terminal-1.0.0-1.wpk → wjz-terminal */
        char *name_copy = g_strdup(ent->d_name);
        char *dash1 = strchr(name_copy, '-');
        char *pkg = name_copy;
        char *ver = "1.0.0";
        if (dash1) {
            char *dash2 = strchr(dash1 + 1, '-');
            if (dash2) {
                *dash2 = '\0';
                ver = dash2 + 1;
                /* 再去掉末尾的 -1.wpk */
                char *dot = strchr(ver, '.');
                if (dot) {
                    char *wpk = strstr(dot, ".wpk");
                    if (wpk) *wpk = '\0';
                }
            }
        }

        /* 显示名映射 */
        const char *display = ent->d_name;
        const char *desc = "可安装的应用";
        const char *icon = "application-x-executable-symbolic";
        if (strstr(pkg, "terminal"))     { display = "终端";     desc = "终端模拟器";       icon = "utilities-terminal-symbolic"; }
        else if (strstr(pkg, "files"))   { display = "文件";     desc = "文件管理器";       icon = "system-file-manager-symbolic"; }
        else if (strstr(pkg, "calc"))    { display = "计算器";   desc = "科学计算器";       icon = "accessories-calculator-symbolic"; }
        else if (strstr(pkg, "clock"))   { display = "时钟";     desc = "时钟与秒表";       icon = "preferences-system-time-symbolic"; }
        else if (strstr(pkg, "winblocker"))  { display = "专注模式";   desc = "窗口拦截与专注";           icon = "preferences-system-privacy-symbolic"; }
        else if (strstr(pkg, "time-machine")){ display = "应用时光机"; desc = "回退应用到历史版本";       icon = "document-open-recent-symbolic"; }
        else if (strstr(pkg, "code-editor")) { display = "代码编辑器"; desc = "编辑已安装应用的源代码";   icon = "text-editor-symbolic"; }

        /* 检查是否已安装（检查 /opt/wpk/apps/ 下是否有对应目录） */
        char install_dir[512];
        snprintf(install_dir, sizeof(install_dir), "/opt/wpk/apps/%s", pkg);
        struct stat st;
        gboolean installed = (stat(install_dir, &st) == 0 && S_ISDIR(st.st_mode));

        StoreEntry *e = g_new0(StoreEntry, 1);
        e->name = g_strdup(display);
        e->desc = g_strdup(installed ? "已安装" : desc);
        e->icon = g_strdup(icon);
        e->pkg_name = g_strdup(pkg);
        e->version = g_strdup(ver);
        e->wpk_path = g_strdup(path);
        e->installed = installed;
        g_ptr_array_add(arr, e);

        g_free(name_copy);
    }
    closedir(dir);
    return arr;
}

/* ── 安装回调 ────────────────────────────────────────────── */

typedef struct {
    GtkButton   *btn;
    GtkLabel    *status;
    char        *wpk_path;
    char        *pkg_name;
} InstallCtx;

static void on_install_done(GObject *src, GAsyncResult *res, gpointer data) {
    InstallCtx *ctx = data;
    GError *err = NULL;
    gint exit_code = 0;
    g_subprocess_wait_check_finish(G_SUBPROCESS(src), res, &err);

    if (err) {
        char *msg = g_strdup_printf("安装失败: %s", err->message);
        gtk_label_set_text(ctx->status, msg);
        g_free(msg);
        g_error_free(err);
    } else {
        gtk_label_set_text(ctx->status, "安装完成 ✓");
        gtk_button_set_label(ctx->btn, "已安装");
        gtk_widget_set_sensitive(GTK_WIDGET(ctx->btn), FALSE);
    }
    g_free(ctx->wpk_path);
    g_free(ctx->pkg_name);
    g_free(ctx);
}

static void on_install_clicked(GtkButton *btn, gpointer data) {
    StoreEntry *entry = data;
    GtkWidget *box = gtk_widget_get_parent(GTK_WIDGET(btn));
    /* 找到 status label（同级的 label） */
    GtkWidget *parent = gtk_widget_get_parent(box);
    GtkLabel *status = NULL;
    GtkWidget *child = gtk_widget_get_first_child(parent);
    while (child) {
        if (GTK_IS_LABEL(child) && child != GTK_WIDGET(btn)) {
            /* 检查是否是 status label */
            const char *css = gtk_widget_get_css_name(child);
            if (css && strcmp(css, "dim-label") == 0) {
                status = GTK_LABEL(child);
                break;
            }
        }
        child = gtk_widget_get_next_sibling(child);
    }
    if (!status) {
        /* 创建临时 status */
        status = GTK_LABEL(gtk_label_new("安装中…"));
        gtk_widget_add_css_class(GTK_WIDGET(status), "dim-label");
    }

    gtk_label_set_text(status, "正在安装…");
    gtk_button_set_label(btn, "安装中…");
    gtk_widget_set_sensitive(GTK_WIDGET(btn), FALSE);

    /* 调用 wpk install */
    char *argv[] = {WPK_BIN, "install", entry->wpk_path, NULL};
    GError *err = NULL;
    GSubprocess *proc = g_subprocess_newv((const char *const *)argv,
                                           G_SUBPROCESS_FLAGS_NONE, &err);
    if (!proc) {
        gtk_label_set_text(status, err->message);
        gtk_button_set_label(btn, "安装");
        gtk_widget_set_sensitive(GTK_WIDGET(btn), TRUE);
        g_error_free(err);
        return;
    }

    InstallCtx *ctx = g_new0(InstallCtx, 1);
    ctx->btn = btn;
    ctx->status = status;
    ctx->wpk_path = g_strdup(entry->wpk_path);
    ctx->pkg_name = g_strdup(entry->pkg_name);
    g_subprocess_wait_check_async(proc, NULL, on_install_done, ctx);
    g_object_unref(proc);
}

/* ── 激活 ────────────────────────────────────────────────── */

static void activate(GtkApplication *app, gpointer user_data) {
    GPtrArray *entries = scan_repo();

    /* 搜索栏 */
    GtkWidget *search = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(search), "搜索应用…");
    gtk_widget_set_margin_start(search, 12);
    gtk_widget_set_margin_end(search, 12);
    gtk_widget_set_margin_top(search, 12);

    /* 内置区 */
    GtkWidget *builtin_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *builtin_title = gtk_label_new("系统内置");
    gtk_label_set_xalign(GTK_LABEL(builtin_title), 0);
    gtk_widget_add_css_class(builtin_title, "heading");
    gtk_widget_set_margin_start(builtin_title, 16);
    gtk_widget_set_margin_top(builtin_title, 12);
    gtk_box_append(GTK_BOX(builtin_box), builtin_title);

    /* 可安装区 */
    GtkWidget *installable_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *installable_title = gtk_label_new("可安装应用");
    gtk_label_set_xalign(GTK_LABEL(installable_title), 0);
    gtk_widget_add_css_class(installable_title, "heading");
    gtk_widget_set_margin_start(installable_title, 16);
    gtk_widget_set_margin_top(installable_title, 12);
    gtk_box_append(GTK_BOX(installable_box), installable_title);

    for (guint i = 0; i < entries->len; i++) {
        StoreEntry *e = g_ptr_array_index(entries, i);

        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), e->name);
        adw_action_row_set_subtitle(ADW_PREFERENCES_ROW(row), e->desc);
        adw_action_row_set_icon_name(ADW_ACTION_ROW(row), e->icon);

        /* 版本标签 */
        GtkWidget *ver_lbl = gtk_label_new(e->version);
        gtk_widget_add_css_class(ver_lbl, "dim-label");
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), ver_lbl);

        /* 状态标签 */
        GtkWidget *status_lbl = gtk_label_new(e->installed ? "" : "可安装");
        gtk_widget_add_css_class(status_lbl, "dim-label");
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), status_lbl);

        /* 按钮 */
        if (e->installed) {
            GtkWidget *btn = gtk_button_new_with_label("已安装");
            gtk_widget_set_sensitive(btn, FALSE);
            gtk_widget_add_css_class(btn, "flat");
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), btn);
        } else {
            GtkWidget *btn = gtk_button_new_with_label("安装");
            gtk_widget_add_css_class(btn, "suggested-action");
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), btn);
            g_signal_connect(btn, "clicked", G_CALLBACK(on_install_clicked), e);
        }

        if (e->installed)
            gtk_box_append(GTK_BOX(builtin_box), row);
        else
            gtk_box_append(GTK_BOX(installable_box), row);
    }

    /* 布局 */
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(content), search);
    gtk_box_append(GTK_BOX(content), builtin_box);
    gtk_box_append(GTK_BOX(content), installable_box);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), content);
    gtk_widget_set_vexpand(scroll, TRUE);

    /* 标题栏 */
    GtkWidget *header = adw_header_bar_new();
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header),
                                    GTK_WIDGET(adw_window_title_new("应用商店", "The-wjz")));

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(root), header);
    gtk_box_append(GTK_BOX(root), scroll);

    /* 窗口 */
    GtkWidget *win = adw_application_window_new(app);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), root);
    gtk_window_set_title(GTK_WINDOW(win), "应用商店");
    gtk_window_set_default_size(GTK_WINDOW(win), 420, 640);
    gtk_window_present(GTK_WINDOW(win));

    g_ptr_array_unref(entries);
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_FLAGS_NONE);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
