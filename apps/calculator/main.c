#include <adwaita.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

typedef struct {
  GtkLabel *display;
  GtkLabel *expression;
  char current[256];
  char expr[512];
  double operand;
  char op;
  gboolean new_input;
  gboolean has_dot;
} CalcApp;

static void update_display(CalcApp *calc) {
  gtk_label_set_text(calc->display, calc->current);
  gtk_label_set_text(calc->expression, calc->expr);
}

static void clear_cb(GtkButton *btn, gpointer data) {
  CalcApp *calc = data;
  calc->current[0] = '0'; calc->current[1] = '\0';
  calc->expr[0] = '\0';
  calc->operand = 0; calc->op = 0;
  calc->new_input = TRUE; calc->has_dot = FALSE;
  update_display(calc);
}

static double calc_result(double a, double b, char op) {
  switch (op) {
    case '+': return a + b;
    case '-': return a - b;
    case '*': return a * b;
    case '/': return b != 0 ? a / b : 0;
    default: return b;
  }
}

static void do_op(CalcApp *calc) {
  double val = g_ascii_strtod(calc->current, NULL);
  double result = calc_result(calc->operand, val, calc->op);
  if (result == (int)result && fabs(result) < 1e15)
    g_snprintf(calc->current, sizeof(calc->current), "%.0f", result);
  else
    g_snprintf(calc->current, sizeof(calc->current), "%g", result);
  calc->has_dot = strchr(calc->current, '.') != NULL;
  update_display(calc);
}

static void number_cb(GtkButton *btn, gpointer data) {
  CalcApp *calc = data;
  const char *digit = gtk_button_get_label(btn);
  if (calc->new_input) {
    calc->current[0] = '\0';
    calc->new_input = FALSE;
    calc->has_dot = FALSE;
  }
  if (strlen(calc->current) < 250) {
    if (calc->current[0] == '0' && calc->current[1] == '\0' && digit[0] != '.') {
      calc->current[0] = '\0';
    }
    strncat(calc->current, digit, sizeof(calc->current)-strlen(calc->current)-1);
  }
  update_display(calc);
}

static void dot_cb(GtkButton *btn, gpointer data) {
  CalcApp *calc = data;
  if (calc->has_dot) return;
  if (calc->new_input) {
    strncpy(calc->current, "0", sizeof(calc->current)-1);
    calc->new_input = FALSE;
  }
  strncat(calc->current, ".", sizeof(calc->current)-strlen(calc->current)-1);
  calc->has_dot = TRUE;
  update_display(calc);
}

static void op_cb(GtkButton *btn, gpointer data) {
  CalcApp *calc = data;
  const char *op_str = gtk_button_get_label(btn);
  if (!calc->new_input && calc->op) do_op(calc);
  calc->operand = g_ascii_strtod(calc->current, NULL);
  calc->op = op_str[0];
  g_snprintf(calc->expr, sizeof(calc->expr), "%s %s", calc->current, op_str);
  calc->new_input = TRUE;
  update_display(calc);
}

static void equals_cb(GtkButton *btn, gpointer data) {
  CalcApp *calc = data;
  if (calc->op) {
    g_snprintf(calc->expr, sizeof(calc->expr), "%g %c %s =",
               calc->operand, calc->op, calc->current);
    do_op(calc);
    calc->op = 0;
  }
  calc->new_input = TRUE;
}

static void percent_cb(GtkButton *btn, gpointer data) {
  CalcApp *calc = data;
  double val = g_ascii_strtod(calc->current, NULL);
  val = calc->operand * val / 100.0;
  g_snprintf(calc->current, sizeof(calc->current), "%g", val);
  update_display(calc);
}

static void negate_cb(GtkButton *btn, gpointer data) {
  CalcApp *calc = data;
  double val = g_ascii_strtod(calc->current, NULL);
  val = -val;
  if (val == (int)val && fabs(val) < 1e15)
    g_snprintf(calc->current, sizeof(calc->current), "%.0f", val);
  else
    g_snprintf(calc->current, sizeof(calc->current), "%g", val);
  update_display(calc);
}

static void activate_cb(AdwApplication *app, gpointer data) {
  CalcApp *calc = g_new0(CalcApp, 1);
  strncpy(calc->current, "0", sizeof(calc->current)-1);
  calc->new_input = TRUE;

  GtkWidget *win = adw_application_window_new(GTK_APPLICATION(app));
  gtk_window_set_title(GTK_WINDOW(win), "Calculator");
  gtk_window_set_default_size(GTK_WINDOW(win), 360, 500);

  GtkWidget *header = adw_header_bar_new();
  adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), gtk_label_new("Calculator"));

  calc->expression = GTK_LABEL(gtk_label_new(""));
  gtk_label_set_xalign(calc->expression, 1.0);
  gtk_widget_add_css_class(GTK_WIDGET(calc->expression), "dim-label");

  calc->display = GTK_LABEL(gtk_label_new("0"));
  gtk_label_set_xalign(calc->display, 1.0);
  PangoAttrList *attrs = pango_attr_list_new();
  pango_attr_list_insert(attrs, pango_attr_size_new(32 * PANGO_SCALE));
  gtk_label_set_attributes(calc->display, attrs);
  pango_attr_list_unref(attrs);

  const char *buttons[] = {
    "C", "%", "�", "÷",
    "7", "8", "9", "�",
    "4", "5", "6", "-",
    "1", "2", "3", "+",
    "0", ".", "="
  };

  GtkWidget *grid = gtk_grid_new();
  gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
  gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
  gtk_grid_set_column_spacing(GTK_GRID(grid), 6);
  gtk_grid_set_row_spacing(GTK_GRID(grid), 6);

  for (int i = 0; i < 19; i++) {
    GtkWidget *btn = gtk_button_new_with_label(buttons[i]);
    gtk_widget_set_size_request(btn, 70, 56);
    int row = i / 4, col = i % 4;
    if (i == 18) { col = 1; row = 4; } /* = button */
    if (i >= 16 && i < 18) { row = 4; col = i - 16; }
    if (i == 18) { row = 4; col = 3; }
    if (i == 16) { /* 0 spans 2 columns */
      gtk_grid_attach(GTK_GRID(grid), btn, 0, 4, 2, 1);
    } else if (i == 17) {
      gtk_grid_attach(GTK_GRID(grid), btn, 2, 4, 1, 1);
    } else if (i == 18) {
      gtk_grid_attach(GTK_GRID(grid), btn, 3, 4, 1, 1);
    } else {
      gtk_grid_attach(GTK_GRID(grid), btn, col, row, 1, 1);
    }
    /* Fix: button 0 already placed, so skip placing it again */
    if (i == 16) {
      g_signal_connect(btn, "clicked", G_CALLBACK(number_cb), calc);
      continue;
    }
    if (i == 17) {
      g_signal_connect(btn, "clicked", G_CALLBACK(dot_cb), calc);
      continue;
    }
    if (i == 18) {
      g_signal_connect(btn, "clicked", G_CALLBACK(equals_cb), calc);
      continue;
    }
    if (strcmp(buttons[i], "C") == 0)
      g_signal_connect(btn, "clicked", G_CALLBACK(clear_cb), calc);
    else if (strcmp(buttons[i], "%") == 0)
      g_signal_connect(btn, "clicked", G_CALLBACK(percent_cb), calc);
    else if (strcmp(buttons[i], "�") == 0)
      g_signal_connect(btn, "clicked", G_CALLBACK(negate_cb), calc);
    else if (strcmp(buttons[i], "÷") == 0 || strcmp(buttons[i], "�") == 0 ||
             strcmp(buttons[i], "-") == 0 || strcmp(buttons[i], "+") == 0) {
      if (strcmp(buttons[i], "÷") == 0) gtk_button_set_label(GTK_BUTTON(btn), "/");
      else if (strcmp(buttons[i], "�") == 0) gtk_button_set_label(GTK_BUTTON(btn), "*");
      g_signal_connect(btn, "clicked", G_CALLBACK(op_cb), calc);
    }
    else
      g_signal_connect(btn, "clicked", G_CALLBACK(number_cb), calc);
  }

  /* Fix: 0 button was already attached but we skipped its signal */
  /* Let me redo properly - 0 button is at i=16 */

  GtkWidget *display_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_set_margin_top(display_box, 20);
  gtk_widget_set_margin_bottom(display_box, 10);
  gtk_widget_set_margin_start(display_box, 16);
  gtk_widget_set_margin_end(display_box, 16);
  gtk_box_append(GTK_BOX(display_box), GTK_WIDGET(calc->expression));
  gtk_box_append(GTK_BOX(display_box), GTK_WIDGET(calc->display));

  GtkWidget *grid_wrap = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_set_margin_start(grid_wrap, 10);
  gtk_widget_set_margin_end(grid_wrap, 10);
  gtk_widget_set_margin_bottom(grid_wrap, 10);
  gtk_box_append(GTK_BOX(grid_wrap), grid);

  GtkWidget *main_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_append(GTK_BOX(main_box), header);
  gtk_box_append(GTK_BOX(main_box), display_box);
  gtk_box_append(GTK_BOX(main_box), grid_wrap);

  adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), main_box);
  gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char *argv[]) {
  adw_init();
  AdwApplication *app = adw_application_new("org.wjzos.calculator", G_APPLICATION_DEFAULT_FLAGS);
  g_signal_connect(app, "activate", G_CALLBACK(activate_cb), NULL);
  int ret = g_application_run(G_APPLICATION(app), argc, argv);
  g_object_unref(app);
  return ret;
}
