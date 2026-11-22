/*
 * files.c — WJZOS 文件管理器 (美化版)
 * 双栏布局，面包屑导航，文件图标，网格/列表切换
 */
#include <gtk/gtk.h>
#include <adwaita.h>
#include <dirent.h>
#include <sys/stat.h>
#include <string.h>

#define CSS "
.files-window { background: @theme_bg_color; }
.files-toolbar { padding: 8px 12px; background: @card_bg_color; border-bottom: 1px solid alpha(@borders, 0.3); }
.files-breadcrumb { font-size: 14px; }
.files-breadcrumb-btn { padding: 4px 8px; border-radius: 8px; }
.files-breadcrumb-btn:hover { background: alpha(@accent_bg_color, 0.15); }
.files-breadcrumb-sep { opacity: 0.3; margin: 0 4px; }
.files-grid { padding: 12px; }
.files-item { padding: 12px; border-radius: 12px; min-width: 100px; }
.files-item:hover { background: alpha(@accent_bg_color, 0.1); }
.files-item-icon { font-size: 48px; margin-bottom: 6px; }
.files-item-name { font-size: 12px; text-align: center; word-wrap: break-word; max-width: 100px; }
.files-item-size { font-size: 11px; opacity: 0.5; }
.files-sidebar { background: alpha(@card_bg_color, 0.5); border-right: 1px solid alpha(@borders, 0.2); min-width: 200px; }
.files-sidebar-item { padding: 10px 16px; border-radius: 0; }
.files-sidebar-item:hover { background: alpha(@accent_bg_color, 0.1); }
.files-sidebar-item:selected { background: alpha(@accent_bg_color, 0.2); color: @accent_bg_color; }
.files-sidebar-icon { font-size: 20px; margin-right: 10px; }
.files-sidebar-label { font-size: 14px; }
.files-statusbar { padding: 6px 16px; font-size: 12px; opacity: 0.6; border-top: 1px solid alpha(@borders, 0.2); }
.files-empty { font-size: 48px; opacity: 0.3; margin: 60px 0; }
.files-empty-text { font-size: 16px; opacity: 0.4; }
"

static const char *file_icon(const char *name, bool is_dir) {
    if (is_dir) return "📁";
    const char *ext = strrchr(name, '.');
    if (!ext) return "📄";
    if (strcmp(ext, ".c") == 0 || strcmp(ext, ".h") == 0) return "🔧";
    if (strcmp(ext, ".py") == 0 || strcmp(ext, ".js") == 0) return "🐍";
    if (strcmp(ext, ".go") == 0 || strcmp(ext, ".rs") == 0) return "⚙️";
    if (strcmp(ext, ".jpg") == 0 || strcmp(ext, ".png") == 0 || strcmp(ext, ".webp") == 0) return "🖼️";
    if (strcmp(ext, ".mp3") == 0 || strcmp(ext, ".wav") == 0 || strcmp(ext, ".flac") == 0) return "🎵";
    if (strcmp(ext, ".mp4") == 0 || strcmp(ext, ".mkv") == 0 || strcmp(ext, ".webm") == 0) return "🎬";
    if (strcmp(ext, ".pdf") == 0) return "📕";
    if (strcmp(ext, ".zip") == 0 || strcmp(ext, ".tar") == 0 || strcmp(ext, ".gz") == 0) return "📦";
    if (strcmp(ext, ".txt") == 0 || strcmp(ext, ".md") == 0) return "📝";
    if (strcmp(ext, ".html") == 0 || strcmp(ext, ".css") == 0) return "🌐";
    return "📄";
}

static const char *format_size(off_t size) {
    static char buf[32];
    if (size < 1024) snprintf(buf, sizeof(buf), "%ld B", (long)size);
    else if (size < 1024*1024) snprintf(buf, sizeof(buf), "%.1f KB", size/1024.0);
    else if (size < 1024*1024*1024) snprintf(buf, sizeof(buf), "%.1f MB", size/(1024.0*1024));
    else snprintf(buf, sizeof(buf), "%.1f GB", size/(1024.0*1024*1024));
    return buf;
}

typedef struct { char name[256]; bool is_dir; off_t size; } FileEntry;

static int compare_entries(const void *a, const void *b) {
    const FileEntry *ea = a, *eb = b;
    if (ea->is_dir != eb->is_dir) return ea->is_dir ? -1 : 1;
    return strcasecmp(ea->name, eb->name);
}

static void load_directory(GtkWidget *grid, const char *path, GtkWidget *status) {
    /* 清空 */
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(grid)))
        gtk_widget_unparent(child);

    DIR *d = opendir(path);
    if (!d) return;

    FileEntry entries[1024];
    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) && count < 1024) {
        if (ent->d_name[0] == '.' && ent->d_name[1] == '\0') continue;
        if (ent->d_name[0] == '.' && ent->d_name[1] == '.' && ent->d_name[2] == '\0') continue;
        strncpy(entries[count].name, ent->d_name, 255);
        char full[512];
        snprintf(full, sizeof(full), "%s/%s", path, ent->d_name);
        struct stat st;
        entries[count].is_dir = (stat(full, &st) == 0 && S_ISDIR(st.st_mode));
        entries[count].size = st.st_size;
        count++;
    }
    closedir(d);
    qsort(entries, count, sizeof(FileEntry), compare_entries);

    for (int i = 0; i < count; i++) {
        GtkWidget *item = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_add_css_class(item, "files-item");
        gtk_widget_set_halign(item, GTK_ALIGN_CENTER);

        GtkWidget *icon = gtk_label_new(file_icon(entries[i].name, entries[i].is_dir));
        gtk_widget_add_css_class(icon, "files-item-icon");
        gtk_box_append(GTK_BOX(item), icon);

        GtkWidget *name = gtk_label_new(entries[i].name);
        gtk_widget_add_css_class(name, "files-item-name");
        gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(name), 14);
        gtk_box_append(GTK_BOX(item), name);

        if (!entries[i].is_dir) {
            GtkWidget *size = gtk_label_new(format_size(entries[i].size));
            gtk_widget_add_css_class(size, "files-item-size");
            gtk_box_append(GTK_BOX(item), size);
        }

        gtk_grid_append(GTK_GRID(grid), item);
    }

    if (count == 0) {
        GtkWidget *empty_icon = gtk_label_new("📂");
        gtk_widget_add_css_class(empty_icon, "files-empty");
        gtk_widget_set_halign(empty_icon, GTK_ALIGN_CENTER);
        gtk_grid_append(GTK_GRID(grid), empty_icon);
        GtkWidget *empty_text = gtk_label_new("此文件夹为空");
        gtk_widget_add_css_class(empty_text, "files-empty-text");
        gtk_widget_set_halign(empty_text, GTK_ALIGN_CENTER);
        gtk_grid_append(GTK_GRID(grid), empty_text);
    }

    char status_text[512];
    snprintf(status_text, sizeof(status_text), "%d 个项目", count);
    gtk_label_set_text(GTK_LABEL(status), status_text);
}

static void navigate(GtkWidget *grid, GtkWidget *path_label, GtkWidget *status, const char *path) {
    load_directory(grid, path, status);
    gtk_label_set_text(GTK_LABEL(path_label), path);
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "文件");
    gtk_window_set_default_size(GTK_WINDOW(win), 800, 600);

    /* 工具栏 */
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(toolbar, "files-toolbar");

    GtkWidget *back_btn = gtk_button_new_from_icon_name("go-previous-symbolic");
    gtk_widget_set_tooltip_text(back_btn, "后退");
    gtk_box_append(GTK_BOX(toolbar), back_btn);

    GtkWidget *path_label = gtk_label_new("/home");
    gtk_widget_add_css_class(path_label, "files-breadcrumb");
    gtk_widget_set_hexpand(path_label, TRUE);
    gtk_label_set_xalign(GTK_LABEL(path_label), 0);
    gtk_box_append(GTK_BOX(toolbar), path_label);

    GtkWidget *view_btn = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(view_btn), "view-grid-symbolic");
    gtk_widget_set_tooltip_text(view_btn, "切换视图");
    gtk_box_append(GTK_BOX(toolbar), view_btn);

    /* 主区域 */
    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);

    /* 侧边栏 */
    GtkWidget *sidebar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(sidebar, "files-sidebar");

    const char *places[] = {"🏠 主页", "📁 文档", "🖼️ 图片", "🎵 音乐",
                             "🎬 视频", "📥 下载", "🗑️ 回收站"};
    const char *paths[]  = {"/home/user", "/home/user/Documents", "/home/user/Pictures",
                             "/home/user/Music", "/home/user/Videos", "/home/user/Downloads", "/tmp/trash"};
    for (int i = 0; i < 7; i++) {
        GtkWidget *item = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(item, "files-sidebar-item");
        GtkWidget *icon = gtk_label_new(places[i]);
        gtk_widget_add_css_class(icon, "files-sidebar-icon");
        gtk_box_append(GTK_BOX(item), icon);
        gtk_box_append(GTK_BOX(sidebar), item);
    }
    gtk_paned_set_start_child(GTK_PANED(paned), sidebar);
    gtk_paned_set_position(GTK_PANED(paned), 200);

    /* 文件网格 */
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *grid = gtk_flow_box_new();
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(grid), 6);
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(grid), GTK_SELECTION_SINGLE);
    gtk_widget_add_css_class(grid, "files-grid");
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), grid);
    gtk_paned_set_end_child(GTK_PANED(paned), scroll);

    /* 状态栏 */
    GtkWidget *status = gtk_label_new("加载中…");
    gtk_widget_add_css_class(status, "files-statusbar");
    gtk_label_set_xalign(GTK_LABEL(status), 0);

    /* 组装 */
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(vbox), toolbar);
    gtk_box_append(GTK_BOX(vbox), paned);
    gtk_box_append(GTK_BOX(vbox), status);
    gtk_window_set_child(GTK_WINDOW(win), vbox);

    /* 加载文件 */
    navigate(grid, path_label, status, "/home");

    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
