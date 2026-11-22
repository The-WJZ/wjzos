/*
 * WJZOS Calculator —计算器 * 包名: The-wjz   开发者 The-wjz
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

#define APP_ID "com.thewjz.calc"

typedef struct {
    GtkLabel   *display;
    GString    *expr;
    GString    *display_str;
    double      result;
    double      pending;
    char        op;
    gboolean    new_input;
    gboolean    has_error;
} CalcApp;

/* ── 显示更新 ────────────────────────────────────────────── */

static void update_display(CalcApp *c) {
    if (c->has_error) {
        gtk_label_set_text(c->display, "错误");
        return;
    }
    if (c->display_str->len > 0)
        gtk_label_set_text(c->display, c->display_str->str);
    else {
        char buf[64];
        g_snprintf(buf, sizeof(buf), "%.10g", c->result);
        gtk_label_set_text(c->display, buf);
    }
}

/* ── 计算 ────────────────────────────────────────────────── */

static double calculate(double a, double b, char op) {
    switch (op) {
        case '+': return a + b;
        case '-': return a - b;
        case '*': return a * b;
        case '/': return b != 0 ? a / b : NAN;
        default:  return b;
    }
}

static void do_op(CalcApp *c) {
    double val = g_ascii_strtod(c->display_str->len ? c->display_str->str : "0", NULL);
    if (c->op && !c->new_input) {
        c->result = calculate(c->result, val, c->op);
        if (isnan(c->result) || isinf(c->result)) c->has_error = TRUE;
    } else {
        c->result = val;
    }
    c->op = 0;
    g_string_truncate(c->display_str, 0);
    c->new_input = TRUE;
    update_display(c);
}

/* ── 按钮回调 ────────────────────────────────────────────── */

static void on_digit(GtkButton *btn, gpointer data) {
    CalcApp *c = data;
    if (c->has_error) return;
    const char *d = gtk_button_get_label(btn);
    if (c->new_input) { g_string_truncate(c->display_str, 0); c->new_input = FALSE; }
    if (d[0] == '.' && strchr(c->display_str->str, '.')) return;
    if (d[0] == '0' && c->display_str->len == 1 && c->display_str->str[0] == '0') return;
    g_string_append(c->display_str, d);
    update_display(c);
}

static void on_op(GtkButton *btn, gpointer data) {
    CalcApp *c = data;
    if (c->has_error) return;
    do_op(c);
    c->op = gtk_button_get_label(btn)[0];
}

static void on_equal(GtkButton *btn, gpointer data) {
    CalcApp *c = data;
    if (c->has_error) return;
    do_op(c);
    char buf[64];
    g_snprintf(buf, sizeof(buf), "%.10g", c->result);
    g_string_assign(c->display_str, buf);
    c->new_input = TRUE;
    update_display(c);
}

static void on_clear(GtkButton *btn, gpointer data) {
    CalcApp *c = data;
    c->result = 0; c->pending = 0; c->op = 0;
    c->new_input = TRUE; c->has_error = FALSE;
    g_string_truncate(c->display_str, 0);
    update_display(c);
}

static void on_backspace(GtkButton *btn, gpointer data) {
    CalcApp *c = data;
    if (c->has_error || c->new_input) return;
    if (c->display_str->len > 0) {
        g_string_truncate(c->display_str, c->display_str->len - 1);
        update_display(c);
    }
}

static void on_percent(GtkButton *btn, gpointer data) {
    CalcApp *c = data;
    if (c->has_error) return;
    double val = g_ascii_strtod(c->display_str->len ? c->display_str->str : "0", NULL);
    val /= 100.0;
    char buf[64];
    g_snprintf(buf, sizeof(buf), "%.10g", val);
    g_string_assign(c->display_str, buf);
    update_display(c);
}

static void on_negate(GtkButton *btn, gpointer data) {
    CalcApp *c = data;
    if (c->has_error) return;
    double val = g_ascii_strtod(c->display_str->len ? c->display_str->str : "0", NULL);
    val = -val;
    char buf[64];
    g_snprintf(buf, sizeof(buf), "%.10g", val);
    g_string_assign(c->display_str, buf);
    update_display(c);
}

/* ── 创建按钮 ────────────────────────────────────────────── */

static GtkWidget *make_btn(const char *label, const char *css_class,
                           GCallback handler, CalcApp *c) {
    GtkWidget *btn = gtk_button_new_with_label(label);
    gtk_widget_set_hexpand(btn, TRUE);
    gtk_widget_set_vexpand(btn, TRUE);
    if (css_class) gtk_widget_add_css_class(btn, css_class);
    g_signal_connect(btn, "clicked", handler, c);
    return btn;
}

/* ── 激洽────────────────────────────────────────────────── */

static void activate(GtkApplication *app, gpointer user_data) {
    CalcApp *c = g_new0(CalcApp, 1);
    c->expr = g_string_new(NULL);
    c->display_str = g_string_new(NULL);
    c->new_input = TRUE;

    /* 显示 */
    c->display = GTK_LABEL(gtk_label_new("0"));
    gtk_label_set_xalign(c->display, 1);
    gtk_widget_add_css_class(GTK_WIDGET(c->display), "title-1");
    gtk_widget_set_margin_start(GTK_WIDGET(c->display), 16);
    gtk_widget_set_margin_end(GTK_WIDGET(c->display), 16);
    gtk_widget_set_margin_top(GTK_WIDGET(c->display), 24);
    gtk_widget_set_margin_bottom(GTK_WIDGET(c->display), 12);

    /* 按钮网格 */
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_widget_set_margin_start(grid, 8);
    gtk_widget_set_margin_end(grid, 8);
    gtk_widget_set_margin_bottom(grid, 8);

    struct { const char *label; int col, row; int w; const char *cls; GCallback cb; } buttons[] = {
        {"C",  0,0,1,"suggested-action",  G_CALLBACK(on_clear)},
        {"⌋", 1,0,1,"flat",              G_CALLBACK(on_backspace)},
        {"%",  2,0,1,"flat",              G_CALLBACK(on_percent)},
        {"/",  3,0,1,"accent",            G_CALLBACK(on_op)},
        {"7",  0,1,1,"flat",              G_CALLBACK(on_digit)},
        {"8",  1,1,1,"flat",              G_CALLBACK(on_digit)},
        {"9",  2,1,1,"flat",              G_CALLBACK(on_digit)},
        {"*",  3,1,1,"accent",            G_CALLBACK(on_op)},
        {"4",  0,2,1,"flat",              G_CALLBACK(on_digit)},
        {"5",  1,2,1,"flat",              G_CALLBACK(on_digit)},
        {"6",  2,2,1,"flat",              G_CALLBACK(on_digit)},
        {"-",  3,2,1,"accent",            G_CALLBACK(on_op)},
        {"1",  0,3,1,"flat",              G_CALLBACK(on_digit)},
        {"2",  1,3,1,"flat",              G_CALLBACK(on_digit)},
        {"3",  2,3,1,"flat",              G_CALLBACK(on_digit)},
        {"+",  3,3,1,"accent",            G_CALLBACK(on_op)},
        {"±",  0,4,1,"flat",              G_CALLBACK(on_negate)},
        {"0",  1,4,1,"flat",              G_CALLBACK(on_digit)},
        {".",  2,4,1,"flat",              G_CALLBACK(on_digit)},
        {"=",  3,4,1,"suggested-action",  G_CALLBACK(on_equal)},
    };
    for (int i = 0; i < (int)(sizeof(buttons)/sizeof(buttons[0])); i++) {
        GtkWidget *btn = make_btn(buttons[i].label, buttons[i].cls, buttons[i].cb, c);
        gtk_grid_attach(GTK_GRID(grid), btn, buttons[i].col, buttons[i].row, buttons[i].w, 1);
    }

    /* 布局 */
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(c->display));
    gtk_box_append(GTK_BOX(box), grid);

    /* 标题格*/
    GtkWidget *header = adw_header_bar_new();
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header),
                                    GTK_WIDGET(adw_window_title_new("计算器", NULL)));
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(root), header);
    gtk_box_append(GTK_BOX(root), box);

    /* 窗口 */
    GtkWidget *win = adw_application_window_new(app);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), root);
    gtk_window_set_title(GTK_WINDOW(win), "计算器");
    gtk_window_set_default_size(GTK_WINDOW(win), 320, 480);
    gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_FLAGS_NONE);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
