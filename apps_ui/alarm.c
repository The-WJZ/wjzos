/*
 * alarm.c — WJZOS 闹钟 (美化版)
 */
#include <gtk/gtk.h>
#include <adwaita.h>

#define CSS "
.alarm-window { background: @theme_bg_color; }
.alarm-header { font-size: 28px; font-weight: 700; padding: 20px 16px 8px; }
.alarm-card { margin: 4px 16px; padding: 16px; background: @card_bg_color; border-radius: 16px; }
.alarm-time { font-size: 48px; font-weight: 200; }
.alarm-label { font-size: 14px; opacity: 0.6; margin-top: 4px; }
.alarm-days { font-size: 12px; opacity: 0.5; margin-top: 4px; }
.alarm-add { margin: 16px; padding: 16px; border-radius: 16px; border: 2px dashed alpha(@borders, 0.3); text-align: center; font-size: 16px; color: @accent_bg_color; }
.alarm-add:hover { background: alpha(@accent_bg_color, 0.05); border-color: @accent_bg_color; }
"

typedef struct { const char *time; const char *label; const char *days; bool enabled; } Alarm;

static Alarm alarms[] = {
    {"07:00", "起床", "周一至周五", true},
    {"08:30", "出门", "工作日", true},
    {"12:00", "午休", "每天", false},
    {"22:00", "睡觉提醒", "每天", true},
};

static GtkWidget *create_alarm_card(const Alarm *a) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(card, "alarm-card");
    gtk_widget_set_valign(card, GTK_ALIGN_CENTER);

    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(info, TRUE);

    GtkWidget *time = gtk_label_new(a->time);
    gtk_widget_add_css_class(time, "alarm-time");
    PangoAttrList *attrs = pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_weight_new(PANGO_WEIGHT_LIGHT));
    pango_attr_list_insert(attrs, pango_attr_size_new(48 * PANGO_SCALE));
    gtk_label_set_attributes(GTK_LABEL(time), attrs);
    pango_attr_list_unref(attrs);
    gtk_label_set_xalign(GTK_LABEL(time), 0);
    gtk_box_append(GTK_BOX(info), time);

    GtkWidget *label = gtk_label_new(a->label);
    gtk_widget_add_css_class(label, "alarm-label");
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_box_append(GTK_BOX(info), label);

    GtkWidget *days = gtk_label_new(a->days);
    gtk_widget_add_css_class(days, "alarm-days");
    gtk_label_set_xalign(GTK_LABEL(days), 0);
    gtk_box_append(GTK_BOX(info), days);

    gtk_box_append(GTK_BOX(card), info);

    GtkWidget *sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(sw), a->enabled);
    gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(card), sw);

    return card;
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, CSS, -1);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = adw_application_window_new(NULL);
    gtk_window_set_title(GTK_WINDOW(win), "闹钟");
    gtk_window_set_default_size(GTK_WINDOW(win), 380, 600);

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(vbox, "alarm-window");

    GtkWidget *header = gtk_label_new("闹钟");
    gtk_widget_add_css_class(header, "alarm-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(vbox), header);

    for (int i = 0; i < 4; i++)
        gtk_box_append(GTK_BOX(vbox), create_alarm_card(&alarms[i]));

    GtkWidget *add = gtk_button_new_with_label("+ 添加闹钟");
    gtk_widget_add_css_class(add, "alarm-add");
    gtk_box_append(GTK_BOX(vbox), add);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), vbox);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
