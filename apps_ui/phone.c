/*
 * phone.c — WJZOS 电话 (美化版)
 * 数字拨号盘 + 通话记录 + 联系人
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.phone-window { background: #000; }
.phone-display { padding: 32px 20px 16px; min-height: 100px; }
.phone-number { font-size: 36px; font-weight: 300; color: white; text-align: center; letter-spacing: 2px; min-height: 48px; }
.phone-hint { font-size: 14px; color: alpha(white, 0.4); text-align: center; margin-top: 4px; }
.phone-grid { padding: 8px 24px; }
.phone-key { min-width: 72px; min-height: 72px; border-radius: 36px; font-size: 28px; font-weight: 300; border: none; margin: 4px; background: #1C1C1E; color: white; }
.phone-key:hover { background: #2C2C2E; }
.phone-key:active { background: #3C3C3E; }
.phone-key-sub { font-size: 10px; color: alpha(white, 0.4); margin-top: -2px; }
.phone-call-btn { min-width: 72px; min-height: 72px; border-radius: 36px; font-size: 32px; border: none; margin: 4px; background: #34C759; color: white; }
.phone-call-btn:hover { background: #30D158; }
.phone-del-btn { background: transparent; color: alpha(white, 0.6); font-size: 24px; }
.phone-tabs { padding: 8px 16px; }
.phone-tab { padding: 10px 0; border-radius: 0; font-size: 13px; min-width: 60px; border: none; background: transparent; color: alpha(white, 0.5); }
.phone-tab:checked { color: white; border-bottom: 2px solid #34C759; }
.phone-call-item { padding: 14px 16px; border-bottom: 1px solid alpha(white, 0.08); }
.phone-call-name { font-size: 16px; color: white; }
.phone-call-detail { font-size: 13px; color: alpha(white, 0.5); margin-top: 2px; }
.phone-call-type { font-size: 12px; }
.phone-call-in { color: #34C759; }
.phone-call-out { color: #FF9F0A; }
.phone-call-miss { color: #FF3B30; }
"

static char number[32] = "";

static void add_digit(GtkWidget *label, char d) {
    size_t len = strlen(number);
    if (len < 15) { number[len] = d; number[len+1] = '\0'; }
    gtk_label_set_text(GTK_LABEL(label), number);
}

static void del_digit(GtkWidget *label) {
    size_t len = strlen(number);
    if (len > 0) { number[len-1] = '\0'; }
    gtk_label_set_text(GTK_LABEL(label), number);
}

static GtkWidget *dial_key(const char *main, const char *sub) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
    GtkWidget *btn = gtk_button_new_with_label(main);
    gtk_widget_add_css_class(btn, "phone-key");
    gtk_box_append(GTK_BOX(box), btn);
    if (sub) {
        GtkWidget *sub_label = gtk_label_new(sub);
        gtk_widget_add_css_class(sub_label, "phone-key-sub");
        gtk_box_append(GTK_BOX(box), sub_label);
    }
    return box;
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "电话");
    gtk_window_set_default_size(GTK_WINDOW(win), 360, 640);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "phone-window");

    /* 标签页 */
    GtkWidget *tabs = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(tabs, "phone-tabs");
    gtk_widget_set_homogeneous(tabs, TRUE);
    const char *tab_names[] = {"📞 拨号", "📋 最近", "👤 联系人"};
    for (int i = 0; i < 3; i++) {
        GtkWidget *btn = gtk_toggle_button_new_with_label(tab_names[i]);
        gtk_widget_add_css_class(btn, "phone-tab");
        if (i == 0) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), TRUE);
        gtk_box_append(GTK_BOX(tabs), btn);
    }
    gtk_box_append(GTK_BOX(vbox), tabs);

    /* 号码显示 */
    GtkWidget *display = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(display, "phone-display");
    GtkWidget *number_label = gtk_label_new("");
    gtk_widget_add_css_class(number_label, "phone-number");
    gtk_box_append(GTK_BOX(display), number_label);
    GtkWidget *hint = gtk_label_new("输入电话号码");
    gtk_widget_add_css_class(hint, "phone-hint");
    gtk_box_append(GTK_BOX(display), hint);
    gtk_box_append(GTK_BOX(vbox), display);

    /* 拨号盘 */
    GtkWidget *grid = gtk_grid_new();
    gtk_widget_add_css_class(grid, "phone-grid");
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);

    struct { const char *m; const char *s; } keys[12] = {
        {"1",""}, {"2","ABC"}, {"3","DEF"}, {"4","GHI"}, {"5","JKL"}, {"6","MNO"},
        {"7","PQRS"}, {"8","TUV"}, {"9","WXYZ"}, {"*",""}, {"0","+"}, {"#",""}
    };
    for (int i = 0; i < 12; i++) {
        GtkWidget *k = dial_key(keys[i].m, keys[i].s[0] ? keys[i].s : NULL);
        gtk_grid_attach(GTK_GRID(grid), k, i % 3, i / 3, 1, 1);
    }

    /* 底部: 删除 + 拨打 */
    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_homogeneous(bottom, TRUE);
    gtk_grid_set_column_homogeneous(GTK_GRID(bottom), TRUE);

    GtkWidget *empty = gtk_label_new("");
    gtk_grid_attach(GTK_GRID(grid), empty, 0, 4, 1, 1);

    GtkWidget *call_btn = gtk_button_new_with_label("📞");
    gtk_widget_add_css_class(call_btn, "phone-call-btn");
    gtk_grid_attach(GTK_GRID(grid), call_btn, 1, 4, 1, 1);

    GtkWidget *del_btn = gtk_button_new_with_label("⌫");
    gtk_widget_add_css_class(del_btn, "phone-key phone-del-btn");
    gtk_grid_attach(GTK_GRID(grid), del_btn, 2, 4, 1, 1);

    gtk_box_append(GTK_BOX(vbox), grid);
    gtk_window_set_child(GTK_WINDOW(win), vbox);

    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
