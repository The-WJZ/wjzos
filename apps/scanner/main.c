/*
 * WJZOS 扫码器 — 无图标应用
 *
 * 仅可通过搜索栏搜索"扫码器"或控制中心打开
 * 系统内写入扫码器无图标机制，防止恶意软件故意隐藏
 *
 * 包名: The-wjz   开发者: The-wjz
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include "../adw-compat.h"

#define APP_ID "com.thewjz.scanner"

/* ═══════════════════════════════════════════════════════════════
 *  扫码器状态
 * ═══════════════════════════════════════════════════════════════ */

typedef enum {
    SCAN_MODE_QR,
    SCAN_MODE_BARCODE,
    SCAN_MODE_URL,
} ScanMode;

typedef struct {
    GtkWidget *window;
    GtkWidget *result_view;
    GtkWidget *history_list;
    GtkWidget *scan_area;
    GtkWidget *mode_switch;
    ScanMode mode;
    gboolean scanning;
    GList *history;  /* GList<char*> */
} ScannerApp;

/* ═══════════════════════════════════════════════════════════════
 *  扫码结果处理
 * ═══════════════════════════════════════════════════════════════ */

static gboolean is_url(const char *text) {
    return g_str_has_prefix(text, "http://") ||
           g_str_has_prefix(text, "https://") ||
           g_str_has_prefix(text, "ftp://");
}

static void process_scan_result(ScannerApp *self, const char *result) {
    if (!result || *result == '\0') return;

    /* 添加到历史 */
    self->history = g_list_prepend(self->history, g_strdup(result));

    /* 显示结果 */
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(self->result_view));

    if (is_url(result)) {
        char *markup = g_strdup_printf("🔗 %s", result);
        if (!markup) return;
        gtk_text_buffer_set_text(buffer, markup, -1);
        g_free(markup);
    } else {
        gtk_text_buffer_set_text(buffer, result, -1);
    }

    /* 更新历史列表 */
    GtkWidget *row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), result);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row),
                                is_url(result) ? "URL" : "文本");
    gtk_list_box_append(GTK_LIST_BOX(self->history_list), row);
}

/* ═══════════════════════════════════════════════════════════════
 *  模拟扫码（实际硬件接入时替换为摄像头驱动调用）
 * ═══════════════════════════════════════════════════════════════ */

static void simulate_scan(ScannerApp *self) {
    /* 模拟扫码结果 — 实际实现需接入摄像头 */
    const char *mock_results[] = {
        "https://wjzos.org",
        "WJZOS-2026-07-23-DEMO",
        "BEGIN:VCARD\nVERSION:3.0\nFN:张三\nTEL:13800138000\nEND:VCARD",
        "https://github.com/wjzos/wjzos",
        "WIFI:T:WPA;S:WJZOS-5G;P:wjz2026;;",
    };
    static int idx = 0;
    process_scan_result(self, mock_results[idx % 5]);
    idx++;
}

/* ═══════════════════════════════════════════════════════════════
 *  UI 回调
 * ═══════════════════════════════════════════════════════════════ */

static void on_scan_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    ScannerApp *self = (ScannerApp *)data;
    self->scanning = TRUE;
    simulate_scan(self);
    self->scanning = FALSE;
}

static void on_copy_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    ScannerApp *self = (ScannerApp *)data;
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(self->result_view));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buffer, &start, &end);
    char *text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
    if (text && *text) {
        GdkDisplay *display = gdk_display_get_default();
        GdkClipboard *clipboard = gdk_display_get_clipboard(display);
        gdk_clipboard_set_text(clipboard, text);
    }
    g_free(text);
}

static void on_open_url_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    ScannerApp *self = (ScannerApp *)data;
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(self->result_view));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buffer, &start, &end);
    char *text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
    if (text && is_url(text)) {
        /* 打开浏览器 */
        char *cmd = g_strdup_printf("wjz-browser '%s' &", text);
        if (!cmd) return;
        system(cmd);
        g_free(cmd);
    }
    g_free(text);
}

static void on_mode_changed(AdwComboRow *row, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    ScannerApp *self = (ScannerApp *)data;
    self->mode = (ScanMode) adw_combo_row_get_selected(row);
}

/* ═══════════════════════════════════════════════════════════════
 *  构建 UI
 * ═══════════════════════════════════════════════════════════════ */

static void activate(GtkApplication *gtk_app, gpointer data) {
    (void)data;

    ScannerApp *self = g_new0(ScannerApp, 1);
    if (!self) return;
    self->mode = SCAN_MODE_QR;

    /* ── 标题栏 ── */
    GtkWidget *header = adw_header_bar_new();
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header),
                                    GTK_WIDGET(adw_window_title_new("扫码器", NULL)));

    /* ── 主内容 ── */
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(content, 16);
    gtk_widget_set_margin_end(content, 16);
    gtk_widget_set_margin_top(content, 16);
    gtk_widget_set_margin_bottom(content, 16);

    /* 扫码区域（占位） */
    GtkWidget *scan_frame = gtk_frame_new(NULL);
    gtk_widget_set_size_request(scan_frame, -1, 200);
    self->scan_area = gtk_drawing_area_new();
    gtk_widget_set_vexpand(self->scan_area, TRUE);
    gtk_frame_set_child(GTK_FRAME(scan_frame), self->scan_area);

    /* 扫码模式选择 */
    self->mode_switch = adw_combo_row_new();
    /* 使用字符串列表 */
    GtkStringList *modes = gtk_string_list_new(NULL);
    gtk_string_list_append(modes, "二维码");
    gtk_string_list_append(modes, "条形码");
    gtk_string_list_append(modes, "URL");
    adw_combo_row_set_model(ADW_COMBO_ROW(self->mode_switch), G_LIST_MODEL(modes));
    g_signal_connect(self->mode_switch, "notify::selected", G_CALLBACK(on_mode_changed), self);

    /* 扫码按钮 */
    GtkWidget *scan_btn = gtk_button_new_with_label("开始扫码");
    gtk_widget_add_css_class(scan_btn, "suggested-action");
    gtk_widget_set_hexpand(scan_btn, TRUE);
    g_signal_connect(scan_btn, "clicked", G_CALLBACK(on_scan_clicked), self);

    /* 结果显示 */
    GtkWidget *result_label = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(result_label),
                         "<span weight='bold'>扫码结果</span>");
    gtk_widget_set_halign(result_label, GTK_ALIGN_START);

    self->result_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(self->result_view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(self->result_view), GTK_WRAP_WORD_CHAR);
    gtk_widget_set_size_request(self->result_view, -1, 80);

    GtkWidget *result_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(result_scroll), self->result_view);
    gtk_widget_set_vexpand(result_scroll, FALSE);

    /* 操作按钮 */
    GtkWidget *action_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *copy_btn = gtk_button_new_with_label("复制");
    GtkWidget *open_btn = gtk_button_new_with_label("打开链接");
    gtk_widget_set_hexpand(copy_btn, TRUE);
    gtk_widget_set_hexpand(open_btn, TRUE);
    g_signal_connect(copy_btn, "clicked", G_CALLBACK(on_copy_clicked), self);
    g_signal_connect(open_btn, "clicked", G_CALLBACK(on_open_url_clicked), self);
    gtk_box_append(GTK_BOX(action_box), copy_btn);
    gtk_box_append(GTK_BOX(action_box), open_btn);

    /* 历史记录 */
    GtkWidget *history_label = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(history_label),
                         "<span weight='bold'>扫码历史</span>");
    gtk_widget_set_halign(history_label, GTK_ALIGN_START);

    self->history_list = gtk_list_box_new();
    gtk_widget_add_css_class(self->history_list, "boxed-list");

    GtkWidget *history_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(history_scroll), self->history_list);
    gtk_widget_set_vexpand(history_scroll, TRUE);

    /* 组装 */
    gtk_box_append(GTK_BOX(content), scan_frame);
    gtk_box_append(GTK_BOX(content), self->mode_switch);
    gtk_box_append(GTK_BOX(content), scan_btn);
    gtk_box_append(GTK_BOX(content), result_label);
    gtk_box_append(GTK_BOX(content), result_scroll);
    gtk_box_append(GTK_BOX(content), action_box);
    gtk_box_append(GTK_BOX(content), history_label);
    gtk_box_append(GTK_BOX(content), history_scroll);

    /* 窗口 */
    GtkWidget *layout = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(layout), header);
    gtk_box_append(GTK_BOX(layout), content);

    self->window = adw_application_window_new(gtk_app);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(self->window), layout);
    gtk_window_set_title(GTK_WINDOW(self->window), "扫码器");
    gtk_window_set_default_size(GTK_WINDOW(self->window), 380, 600);
    gtk_window_present(GTK_WINDOW(self->window));
}

/* ═══════════════════════════════════════════════════════════════
 *  主函数
 * ═══════════════════════════════════════════════════════════════ */

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
