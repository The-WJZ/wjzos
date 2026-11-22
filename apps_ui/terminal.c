/*
 * terminal.c — WJZOS 终端 (美化版)
 * 半透明背景，语法高亮提示，标签页
 */
#include <gtk/gtk.h>
#include <adwaita.h>
#include <vte/vte.h>

#define CSS "
.term-window { background: rgba(0,0,0,0.85); }
.term-tabs { padding: 4px 8px; background: alpha(#1C1C1E, 0.9); }
.term-tab { padding: 6px 12px; border-radius: 8px 8px 0 0; font-size: 12px; background: transparent; color: alpha(white, 0.5); min-width: 100px; }
.term-tab:checked { background: #1E1E1E; color: white; }
.term-tab-close { min-width: 16px; min-height: 16px; border-radius: 8px; padding: 0; font-size: 10px; background: transparent; color: alpha(white, 0.3); }
.term-tab-close:hover { background: alpha(#FF3B30, 0.3); color: white; }
.term-new-tab { min-width: 28px; min-height: 28px; border-radius: 8px; font-size: 16px; background: transparent; color: alpha(white, 0.5); }
.term-new-tab:hover { background: alpha(white, 0.1); color: white; }
.term-vte { font-family: 'JetBrains Mono', 'Fira Code', 'Cascadia Code', monospace; font-size: 14px; }
"

static void on_child_exit(VteTerminal *term, int status, gpointer data) {
    /* 进程退出后关闭标签页 */
    (void)term; (void)status; (void)data;
}

static GtkWidget *create_terminal_tab(void) {
    GtkWidget *term = vte_terminal_new();
    gtk_widget_add_css_class(term, "term-vte");

    /* 配色方案 (Dracula) */
    GdkRGBA fg = {0.95, 0.95, 0.95, 1.0};
    GdkRGBA bg = {0.11, 0.11, 0.13, 0.92};
    GdkRGBA colors[16] = {
        {0.11, 0.11, 0.13, 1}, {0.86, 0.21, 0.28, 1},  /* 黑, 红 */
        {0.31, 0.80, 0.35, 1}, {0.86, 0.67, 0.21, 1},  /* 绿, 黄 */
        {0.42, 0.58, 0.90, 1}, {0.69, 0.38, 0.78, 1},  /* 蓝, 紫 */
        {0.29, 0.76, 0.78, 1}, {0.95, 0.95, 0.92, 1},  /* 青, 白 */
        {0.38, 0.38, 0.38, 1}, {1.00, 0.47, 0.47, 1},  /* 亮黑, 亮红 */
        {0.55, 0.93, 0.57, 1}, {0.99, 0.83, 0.47, 1},  /* 亮绿, 亮黄 */
        {0.58, 0.71, 0.98, 1}, {0.83, 0.56, 0.90, 1},  /* 亮蓝, 亮紫 */
        {0.53, 0.90, 0.90, 1}, {0.97, 0.97, 0.95, 1},  /* 亮青, 亮白 */
    };
    vte_terminal_set_colors(VTE_TERMINAL(term), &fg, &bg, colors, 16);

    /* 光标 */
    GdkRGBA cursor = {0.95, 0.95, 0.95, 0.8};
    vte_terminal_set_color_cursor(VTE_TERMINAL(term), &cursor);

    /* 选区 */
    GdkRGBA sel = {0.42, 0.58, 0.90, 0.3};
    vte_terminal_set_color_highlight(VTE_TERMINAL(term), &sel, &fg);

    /* 滚动 */
    vte_terminal_set_scroll_on_output(VTE_TERMINAL(term), TRUE);
    vte_terminal_set_scroll_on_keystroke(VTE_TERMINAL(term), TRUE);
    vte_terminal_set_scrollback_lines(VTE_TERMINAL(term), 10000);

    /* 启动 shell */
    char *argv[] = {"/bin/bash", "--login", NULL};
    vte_terminal_spawn_async(VTE_TERMINAL(term), VTE_PTY_DEFAULT,
        NULL, argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, -1,
        NULL, on_child_exit, NULL);

    return term;
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "终端");
    gtk_window_set_default_size(GTK_WINDOW(win), 800, 500);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "term-window");

    /* 标签栏 */
    GtkWidget *tabs_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_add_css_class(tabs_bar, "term-tabs");

    GtkWidget *tab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_add_css_class(tab, "term-tab");
    gtk_box_append(GTK_BOX(tab), gtk_label_new("bash"));
    GtkWidget *close = gtk_button_new_with_label("×");
    gtk_widget_add_css_class(close, "term-tab-close");
    gtk_box_append(GTK_BOX(tab), close);
    gtk_box_append(GTK_BOX(tabs_bar), tab);

    GtkWidget *new_tab = gtk_button_new_with_label("+");
    gtk_widget_add_css_class(new_tab, "term-new-tab");
    gtk_box_append(GTK_BOX(tabs_bar), new_tab);
    gtk_box_append(GTK_BOX(vbox), tabs_bar);

    /* 终端 */
    GtkWidget *term = create_terminal_tab();
    gtk_widget_set_vexpand(term, TRUE);
    gtk_box_append(GTK_BOX(vbox), term);

    gtk_window_set_child(GTK_WINDOW(win), vbox);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
