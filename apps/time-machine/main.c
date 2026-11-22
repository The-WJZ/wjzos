/*
 * WJZOS App Time Machine — 应用时光机
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include "../adw-compat.h"

#define APP_ID       "com.thewjz.time-machine"
#define WPK_ROOT     "/opt/wpk"
#define WPK_APPS     "/opt/wpk/apps"
#define WPK_HISTORY  "/opt/wpk/history"
#define WPK_BIN      "/usr/bin/wpk"

static const char *excluded[] = {"wjz-settings", "wjz-store", NULL};

static gboolean is_excluded(const char *name) {
    for (int i = 0; excluded[i]; i++)
        if (g_strcmp0(name, excluded[i]) == 0) return TRUE;
    return FALSE;
}

typedef struct {
    char *version;
    char *timestamp;
    char *wpk_path;
} VersionEntry;

static void version_free(VersionEntry *v) {
    g_free(v->version); g_free(v->timestamp); g_free(v->wpk_path); g_free(v);
}

typedef struct {
    char       *pkg_name;
    char       *display_name;
    char       *current_version;
    char       *icon;
    GPtrArray  *versions;
    GtkWidget  *row;
} AppEntry;

static void app_entry_free(AppEntry *e) {
    g_free(e->pkg_name); g_free(e->display_name);
    g_free(e->current_version); g_free(e->icon);
    if (e->versions) g_ptr_array_unref(e->versions);
    g_free(e);
}

static const char *display_name_for(const char *pkg) {
    if (strstr(pkg, "terminal"))     return "终端";
    if (strstr(pkg, "files"))        return "文件管理器";
    if (strstr(pkg, "calc"))         return "计算器";
    if (strstr(pkg, "clock"))        return "时钟";
    if (strstr(pkg, "winblocker"))   return "专注模式";
    if (strstr(pkg, "font"))         return "字体工坊";
    return pkg;
}

static const char *icon_for(const char *pkg) {
    if (strstr(pkg, "terminal"))     return "utilities-terminal-symbolic";
    if (strstr(pkg, "files"))        return "system-file-manager-symbolic";
    if (strstr(pkg, "calc"))         return "accessories-calculator-symbolic";
    if (strstr(pkg, "clock"))        return "preferences-system-time-symbolic";
    if (strstr(pkg, "winblocker"))   return "preferences-system-privacy-symbolic";
    if (strstr(pkg, "font"))         return "preferences-desktop-font-symbolic";
    return "application-x-executable-symbolic";
}

static GPtrArray *scan_apps(void) {
    GPtrArray *apps = g_ptr_array_new_with_free_func((GDestroyNotify)app_entry_free);

    DIR *dir = opendir(WPK_APPS);
    if (!dir) return apps;

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        if (is_excluded(ent->d_name)) continue;

        char app_dir[512];
        snprintf(app_dir, sizeof(app_dir), "%s/%s", WPK_APPS, ent->d_name);
        struct stat st;
        if (stat(app_dir, &st) != 0 || !S_ISDIR(st.st_mode)) continue;

        AppEntry *e = g_new0(AppEntry, 1);
        e->pkg_name = g_strdup(ent->d_name);
        e->display_name = g_strdup(display_name_for(ent->d_name));
        e->icon = g_strdup(icon_for(ent->d_name));
        e->current_version = g_strdup("未知");
        e->versions = g_ptr_array_new_with_free_func((GDestroyNotify)version_free);

        char manifest[512];
        snprintf(manifest, sizeof(manifest), "%s/manifest.toml", app_dir);
        FILE *f = fopen(manifest, "r");
        if (f) {
            char line[256];
            while (fgets(line, sizeof(line), f)) {
                if (g_str_has_prefix(line, "version")) {
                    char *eq = strchr(line, '=');
                    if (eq) {
                        char *v = eq + 1;
                        while (*v == ' ' || *v == '\t') v++;
                        char *end = v + strlen(v) - 1;
                        while (end > v && (*end == '\n' || *end == '\r' || *end == '"' || *end == ' ')) *end-- = '\0';
                        if (*v == '"') v++;
                        g_free(e->current_version);
                        e->current_version = g_strdup(v);
                    }
                }
            }
            fclose(f);
        }

        char hist_dir[512];
        snprintf(hist_dir, sizeof(hist_dir), "%s/%s", WPK_HISTORY, ent->d_name);
        DIR *hdir = opendir(hist_dir);
        if (hdir) {
            struct dirent *hent;
            while ((hent = readdir(hdir)) != NULL) {
                if (!g_str_has_suffix(hent->d_name, ".wpk")) continue;
                char wpk_path[512];
                snprintf(wpk_path, sizeof(wpk_path), "%s/%s", hist_dir, hent->d_name);

                char *dup = g_strdup(hent->d_name);
                char *ver_start = strchr(dup, '-');
                if (ver_start) {
                    ver_start++;
                    char *dot_wpk = strstr(ver_start, ".wpk");
                    if (dot_wpk) *dot_wpk = '\0';
                }

                struct stat fst;
                char ts[64] = "未知";
                if (stat(wpk_path, &fst) == 0) {
                    struct tm *tm = localtime(&fst.st_mtime);
                    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M", tm);
                }

                VersionEntry *ve = g_new0(VersionEntry, 1);
                ve->version = g_strdup(ver_start ? ver_start : "?");
                ve->timestamp = g_strdup(ts);
                ve->wpk_path = g_strdup(wpk_path);
                g_ptr_array_add(e->versions, ve);
                g_free(dup);
            }
            closedir(hdir);
        }

        g_ptr_array_add(apps, e);
    }
    closedir(dir);
    return apps;
}

/* ── 回退操作 ────────────────────────────────────────────── */

typedef struct {
    GtkWindow *win;
    char      *pkg_name;
    char      *wpk_path;
} RollbackCtx;

static void on_rollback_done(GObject *src, GAsyncResult *res, gpointer data) {
    RollbackCtx *ctx = data;
    GError *err = NULL;
    g_subprocess_wait_check_finish(G_SUBPROCESS(src), res, &err);

    GtkWidget *dlg;
    if (err) {
        char *msg = g_strdup_printf("回退失败: %s", err->message);
        dlg = adw_message_dialog_new(ctx->win, "错误", NULL);
        adw_message_dialog_body(ADW_MESSAGE_DIALOG(dlg), msg);
        g_free(msg);
        g_error_free(err);
    } else {
        dlg = adw_message_dialog_new(ctx->win, "回退成功", NULL);
        adw_message_dialog_body(ADW_MESSAGE_DIALOG(dlg),
            "应用已回退到历史版本。\n重启后生效。");
    }
    adw_message_dialog_add_response(ADW_MESSAGE_DIALOG(dlg), "ok", "好的");
    adw_dialog_present(ADW_DIALOG(dlg), GTK_WIDGET(ctx->win));

    g_free(ctx->pkg_name);
    g_free(ctx->wpk_path);
    g_free(ctx);
}

static void do_rollback(RollbackCtx *ctx) {
    char *argv[] = {WPK_BIN, "install", ctx->wpk_path, NULL};
    GError *err = NULL;
    GSubprocess *proc = g_subprocess_newv((const char *const *)argv,
                                           G_SUBPROCESS_FLAGS_NONE, &err);
    if (!proc) {
        GtkWidget *dlg = adw_message_dialog_new(ctx->win, "错误", NULL);
        adw_message_dialog_body(ADW_MESSAGE_DIALOG(dlg), err->message);
        adw_message_dialog_add_response(ADW_MESSAGE_DIALOG(dlg), "ok", "好的");
        adw_dialog_present(ADW_DIALOG(dlg), GTK_WIDGET(ctx->win));
        g_error_free(err);
        g_free(ctx->pkg_name); g_free(ctx->wpk_path); g_free(ctx);
        return;
    }
    g_subprocess_wait_check_async(proc, NULL, on_rollback_done, ctx);
    g_object_unref(proc);
}

static void do_rollback(RollbackCtx *ctx);
static void show_versions(GtkWindow *win, AppEntry *entry);
static void on_confirm_response(AdwMessageDialog *d, char *r, gpointer ud);

/* ── 回调函数 ────────────────────────────────────────────── */

static void on_rollback_btn_clicked(GtkButton *b, gpointer data) {
    RollbackCtx *c = data;
    GtkWidget *confirm = adw_message_dialog_new(c->win, "确认回退", NULL);
    adw_message_dialog_body(ADW_MESSAGE_DIALOG(confirm),
        "确定要回退到此历史版本吗？\n当前版本将被覆盖。");
    adw_message_dialog_add_response(ADW_MESSAGE_DIALOG(confirm), "cancel", "取消");
    adw_message_dialog_add_response(ADW_MESSAGE_DIALOG(confirm), "ok", "确认回退");
    adw_message_dialog_set_response_appearance(ADW_MESSAGE_DIALOG(confirm), "ok",
        ADW_RESPONSE_DESTRUCTIVE);
    adw_message_dialog_set_default_response(ADW_MESSAGE_DIALOG(confirm), "cancel");
    g_signal_connect(confirm, "response", G_CALLBACK(on_confirm_response), c);
    adw_dialog_present(ADW_DIALOG(confirm), GTK_WIDGET(c->win));
}

static void on_confirm_response(AdwMessageDialog *d, char *r, gpointer ud) {
    (void)d;
    if (g_strcmp0(r, "ok") == 0) {
        do_rollback(ud);
    }
}

static void on_version_history_clicked(GtkButton *b, gpointer data) {
    AppEntry *entry = data;
    GtkWidget *w = gtk_widget_get_ancestor(GTK_WIDGET(b), GTK_TYPE_WINDOW);
    show_versions(GTK_WINDOW(w), entry);
}

/* ── 版本详情弹窗 ────────────────────────────────────────── */

static void show_versions(GtkWindow *win, AppEntry *entry) {
    GtkWidget *dlg = adw_dialog_new();
    adw_dialog_set_title(dlg, entry->display_name);
    adw_dialog_set_content_width(dlg, 400);
    adw_dialog_set_content_height(dlg, 480);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);

    char current[256];
    g_snprintf(current, sizeof(current), "当前版本: %s", entry->current_version);
    GtkWidget *cur_label = gtk_label_new(current);
    gtk_widget_add_css_class(cur_label, "heading");
    gtk_label_set_xalign(GTK_LABEL(cur_label), 0);
    gtk_box_append(GTK_BOX(box), cur_label);

    GtkWidget *hist_label = gtk_label_new("可回退的历史版本:");
    gtk_label_set_xalign(GTK_LABEL(hist_label), 0);
    gtk_widget_add_css_class(hist_label, "dim-label");
    gtk_widget_set_margin_top(hist_label, 12);
    gtk_box_append(GTK_BOX(box), hist_label);

    if (entry->versions->len == 0) {
        GtkWidget *no_hist = gtk_label_new("暂无历史版本");
        gtk_widget_add_css_class(no_hist, "dim-label");
        gtk_widget_set_margin_top(no_hist, 24);
        gtk_box_append(GTK_BOX(box), no_hist);
    }

    for (guint i = 0; i < entry->versions->len; i++) {
        VersionEntry *ve = g_ptr_array_index(entry->versions, i);

        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), ve->version);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), ve->timestamp);

        GtkWidget *btn = gtk_button_new_with_label("回退");
        gtk_widget_add_css_class(btn, "destructive-action");
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), btn);

        RollbackCtx *ctx = g_new0(RollbackCtx, 1);
        ctx->win = win;
        ctx->pkg_name = g_strdup(entry->pkg_name);
        ctx->wpk_path = g_strdup(ve->wpk_path);
        g_signal_connect(btn, "clicked", G_CALLBACK(on_rollback_btn_clicked), ctx);

        gtk_box_append(GTK_BOX(box), row);
    }

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), box);
    gtk_widget_set_vexpand(scroll, TRUE);

    GtkWidget *content = adw_toolbar_view_new();
    GtkWidget *header = adw_header_bar_new();
    adw_toolbar_view_add_top(ADW_TOOLBAR_VIEW(content), header);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(content), scroll);

    adw_dialog_set_child(dlg, content);
    adw_dialog_present(dlg, GTK_WIDGET(win));
}

/* ── 激活 ────────────────────────────────────────────────── */

static void activate(GtkApplication *app, gpointer user_data) {
    (void)user_data;
    GPtrArray *apps = scan_apps();

    GtkWidget *header = adw_header_bar_new();
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header),
                                    GTK_WIDGET(adw_window_title_new("应用时光机", "回退到任意历史版本")));

    GtkWidget *desc = gtk_label_new(
        "选择应用，查看历史版本并回退。\n"
        "设置和应用商店不可回退。");
    gtk_label_set_xalign(GTK_LABEL(desc), 0);
    gtk_widget_add_css_class(desc, "dim-label");
    gtk_widget_set_margin_start(desc, 16);
    gtk_widget_set_margin_end(desc, 16);
    gtk_widget_set_margin_top(desc, 12);

    GtkWidget *list_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_start(list_box, 8);
    gtk_widget_set_margin_end(list_box, 8);
    gtk_widget_set_margin_top(list_box, 8);

    if (apps->len == 0) {
        GtkWidget *empty = gtk_label_new("没有可管理的应用");
        gtk_widget_add_css_class(empty, "dim-label");
        gtk_widget_set_margin_top(empty, 48);
        gtk_box_append(GTK_BOX(list_box), empty);
    }

    for (guint i = 0; i < apps->len; i++) {
        AppEntry *e = g_ptr_array_index(apps, i);

        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), e->display_name);
        adw_action_row_set_icon_name(ADW_ACTION_ROW(row), e->icon);

        char subtitle[256];
        g_snprintf(subtitle, sizeof(subtitle), "当前: %s · %u 个历史版本",
                   e->current_version, e->versions->len);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);

        GtkWidget *btn = gtk_button_new_from_icon_name("document-open-recent-symbolic");
        gtk_widget_set_tooltip_text(btn, "查看历史版本");
        gtk_widget_add_css_class(btn, "flat");
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), btn);
        adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row), btn);

        e->row = row;
        gtk_box_append(GTK_BOX(list_box), row);
    }

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), list_box);
    gtk_widget_set_vexpand(scroll, TRUE);

    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(content), header);
    gtk_box_append(GTK_BOX(content), desc);
    gtk_box_append(GTK_BOX(content), scroll);

    GtkWidget *win = adw_application_window_new(app);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), content);
    gtk_window_set_title(GTK_WINDOW(win), "应用时光机");
    gtk_window_set_default_size(GTK_WINDOW(win), 420, 600);

    for (guint i = 0; i < apps->len; i++) {
        AppEntry *e = g_ptr_array_index(apps, i);
        GtkWidget *btn = adw_action_row_get_activatable_widget(ADW_ACTION_ROW(e->row));
        if (btn) {
            g_signal_connect(btn, "clicked", G_CALLBACK(on_version_history_clicked), e);
        }
    }

    gtk_window_present(GTK_WINDOW(win));
    g_ptr_array_unref(apps);
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
