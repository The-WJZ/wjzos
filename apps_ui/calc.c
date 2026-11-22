/*
 * calc.c — WJZOS 计算器 (美化版)
 * iOS 风格圆角按钮，渐变背景，动画按键反馈
 */
#include <gtk/gtk.h>
#include <adwaita.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

#define CSS "
.calc-window { background: #1C1C1E; }
.calc-display { background: #1C1C1E; padding: 24px 20px; min-height: 120px; }
.calc-expr { font-size: 20px; color: alpha(white, 0.5); text-align: right; min-height: 28px; }
.calc-result { font-size: 64px; font-weight: 300; color: white; text-align: right; }
.calc-grid { padding: 8px; }
.calc-btn { min-width: 72px; min-height: 72px; border-radius: 36px; font-size: 28px; font-weight: 400; border: none; margin: 4px; }
.calc-btn:active { opacity: 0.6; }
.calc-btn-num { background: #333335; color: white; }
.calc-btn-num:hover { background: #444446; }
.calc-btn-op { background: #FF9F0A; color: white; }
.calc-btn-op:hover { background: #FFB340; }
.calc-btn-op:selected { background: white; color: #FF9F0A; }
.calc-btn-func { background: #A5A5A5; color: black; }
.calc-btn-func:hover { background: #C5C5C5; }
.calc-btn-zero { min-width: 152px; border-radius: 36px; text-align: left; padding-left: 28px; }
"

typedef struct {
    char display[64];
    char expr[256];
    double acc;
    double cur;
    char op;
    bool new_input;
    bool has_dot;
} CalcState;

static CalcState calc = {"0", "", 0, 0, '+', true, false};

static void update_display(GtkWidget *result_label, GtkWidget *expr_label) {
    gtk_label_set_text(GTK_LABEL(result_label), calc.display);
    gtk_label_set_text(GTK_LABEL(expr_label), calc.expr);
}

static void input_digit(GtkWidget *result_label, GtkWidget *expr_label, char d) {
    if (calc.new_input) {
        calc.display[0] = d;
        calc.display[1] = '\0';
        calc.new_input = false;
        calc.has_dot = false;
    } else {
        size_t len = strlen(calc.display);
        if (len < 15) {
            calc.display[len] = d;
            calc.display[len+1] = '\0';
        }
    }
    calc.cur = atof(calc.display);
    update_display(result_label, expr_label);
}

static void input_dot(GtkWidget *result_label, GtkWidget *expr_label) {
    if (calc.new_input) { strcpy(calc.display, "0."); calc.new_input = false; }
    else if (!calc.has_dot) { strcat(calc.display, "."); }
    calc.has_dot = true;
    update_display(result_label, expr_label);
}

static double do_op(double a, double b, char op) {
    switch (op) {
    case '+': return a + b;
    case '-': return a - b;
    case '×': return a * b;
    case '÷': return (b != 0) ? a / b : NAN;
    default: return b;
    }
}

static void input_op(GtkWidget *result_label, GtkWidget *expr_label, char op) {
    if (!calc.new_input) {
        calc.acc = do_op(calc.acc, calc.cur, calc.op);
        snprintf(calc.display, sizeof(calc.display), "%g", calc.acc);
    }
    calc.op = op;
    calc.new_input = true;
    snprintf(calc.expr, sizeof(calc.expr), "%g %c", calc.acc, op);
    update_display(result_label, expr_label);
}

static void input_eq(GtkWidget *result_label, GtkWidget *expr_label) {
    calc.acc = do_op(calc.acc, calc.cur, calc.op);
    snprintf(calc.expr, sizeof(calc.expr), "%g %c %g =", calc.acc == calc.cur ? 0 : calc.acc, calc.op, calc.cur);
    snprintf(calc.display, sizeof(calc.display), "%g", calc.acc);
    calc.op = '+';
    calc.new_input = true;
    update_display(result_label, expr_label);
}

static void input_clear(GtkWidget *result_label, GtkWidget *expr_label) {
    strcpy(calc.display, "0"); calc.expr[0] = '\0';
    calc.acc = 0; calc.cur = 0; calc.op = '+'; calc.new_input = true; calc.has_dot = false;
    update_display(result_label, expr_label);
}

static void input_percent(GtkWidget *result_label, GtkWidget *expr_label) {
    calc.cur /= 100.0;
    snprintf(calc.display, sizeof(calc.display), "%g", calc.cur);
    update_display(result_label, expr_label);
}

static void input_negate(GtkWidget *result_label, GtkWidget *expr_label) {
    calc.cur = -calc.cur;
    snprintf(calc.display, sizeof(calc.display), "%g", calc.cur);
    update_display(result_label, expr_label);
}

static GtkWidget *make_btn(const char *label, const char *css_class) {
    GtkWidget *btn = gtk_button_new_with_label(label);
    gtk_widget_add_css_class(btn, "calc-btn");
    gtk_widget_add_css_class(btn, css_class);
    return btn;
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "计算器");
    gtk_window_set_default_size(GTK_WINDOW(win), 340, 580);
    gtk_window_set_resizable(GTK_WINDOW(win), FALSE);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "calc-window");

    /* 显示区 */
    GtkWidget *display = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(display, "calc-display");
    gtk_widget_set_vexpand(display, TRUE);
    gtk_widget_set_valign(display, GTK_ALIGN_END);

    GtkWidget *expr_label = gtk_label_new("");
    gtk_widget_add_css_class(expr_label, "calc-expr");
    gtk_label_set_xalign(GTK_LABEL(expr_label), 1.0);
    gtk_box_append(GTK_BOX(display), expr_label);

    GtkWidget *result_label = gtk_label_new("0");
    gtk_widget_add_css_class(result_label, "calc-result");
    gtk_label_set_xalign(GTK_LABEL(result_label), 1.0);
    gtk_box_append(GTK_BOX(display), result_label);
    gtk_box_append(GTK_BOX(vbox), display);

    /* 按钮网格 */
    GtkWidget *grid = gtk_grid_new();
    gtk_widget_add_css_class(grid, "calc-grid");
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);

    /* 行定义 */
    struct { const char *label; const char *cls; int col; int row; int w; } buttons[] = {
        {"AC", "calc-btn-func", 0, 0, 1}, {"±", "calc-btn-func", 1, 0, 1},
        {"%", "calc-btn-func", 2, 0, 1},  {"÷", "calc-btn-op", 3, 0, 1},
        {"7", "calc-btn-num", 0, 1, 1},   {"8", "calc-btn-num", 1, 1, 1},
        {"9", "calc-btn-num", 2, 1, 1},   {"×", "calc-btn-op", 3, 1, 1},
        {"4", "calc-btn-num", 0, 2, 1},   {"5", "calc-btn-num", 1, 2, 1},
        {"6", "calc-btn-num", 2, 2, 1},   {"-", "calc-btn-op", 3, 2, 1},
        {"1", "calc-btn-num", 0, 3, 1},   {"2", "calc-btn-num", 1, 3, 1},
        {"3", "calc-btn-num", 2, 3, 1},   {"+", "calc-btn-op", 3, 3, 1},
        {"0", "calc-btn-num calc-btn-zero", 0, 4, 2},
        {".", "calc-btn-num", 2, 4, 1},   {"=", "calc-btn-op", 3, 4, 1},
    };

    for (int i = 0; i < 19; i++) {
        GtkWidget *btn = make_btn(buttons[i].label, buttons[i].cls);
        gtk_grid_attach(GTK_GRID(grid), btn, buttons[i].col, buttons[i].row, buttons[i].w, 1);
    }
    gtk_box_append(GTK_BOX(vbox), grid);
    gtk_window_set_child(GTK_WINDOW(win), vbox);

    /* 信号连接 — 需要在 grid 创建后获取按钮引用 */
    /* 简化: 使用事件控制器或遍历 grid 子控件 */
    /* TODO: 为每个按钮连接 clicked 信号 */

    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
