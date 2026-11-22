/*
 * WJZOS Terminal — 终端模拟器
 * 包名: The-wjz   开发者: The-wjz
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include <vte/vte.h>

#define APP_ID "com.thewjz.terminal"

static void child_ready(VteTerminal *term, GPid pid, GError *error, gpointer data) {
    if (error) {
        g_printerr("终端启动失败: %s\n", error->message);
        g_error_free(error);
    }
}

static void activate(GtkApplication *app, gpointer user_data) {
    /* 终端部件 */
    GtkWidget *terminal = vte_terminal_new();
    VteTerminal *term = VTE_TERMINAL(terminal);

    /* 配色 */
    GdkRGBA fg = {.red=0.9, .green=0.9, .blue=0.9, .alpha=1.0};
    GdkRGBA bg = {.red=0.12, .green=0.12, .blue=0.15, .alpha=1.0};
    vte_terminal_set_colors(term, &fg, &bg, NULL, 0);

    /* 字体 */
    PangoFontDescription *font = pango_font_description_from_string("Monospace 13");
    vte_terminal_set_font(term, font);
    pango_font_description_free(font);

    /* 滚回行数 */
    vte_terminal_set_scrollback_lines(term, 10000);

    /* 光标 */
    vte_terminal_set_cursor_blink_mode(term, VTE_CURSOR_BLINK_ON);
    vte_terminal_set_cursor_shape(term, VTE_CURSOR_SHAPE_BLOCK);

    /* 启动 shell */
    char *envp[] = {NULL};
    char *argv[] = {g_strdup(g_getenv("SHELL") ? g_getenv("SHELL") : "/bin/sh"), NULL};
    vte_terminal_spawn_async(term, VTE_PTY_DEFAULT, NULL, argv, envp,
                             G_SPAWN_DEFAULT, NULL, NULL, NULL, -1, NULL,
                             (VteTerminalSpawnAsyncCallback)child_ready, NULL);

    /* 工具栏 */
    GtkWidget *header = adw_header_bar_new();
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header),
                                    GTK_WIDGET(adw_window_title_new("终端", NULL)));

    /* 新标签页按钮 */
    GtkWidget *new_btn = gtk_button_new_from_icon_name("tab-new-symbolic");
    gtk_widget_set_tooltip_text(new_btn, "新标签");
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), new_btn);

    /* 布局 */
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(box), header);
    gtk_box_append(GTK_BOX(box), terminal);
    gtk_widget_set_vexpand(terminal, TRUE);

    /* 窗口 */
    GtkWidget *win = adw_application_window_new(app);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_set_title(GTK_WINDOW(win), "终端");
    gtk_window_set_default_size(GTK_WINDOW(win), 640, 480);
    gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
