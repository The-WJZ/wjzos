#include <adwaita.h>
#include <gtk/gtk.h>
#include "../../shell/system-services.h"
#include "../../libwjz/wjz-log.h"
#include "../adw-compat.h"
#define APP_ID "com.thewjz.contacts"
static GtkWidget *list_box;
static GtkWidget *search_entry;
typedef struct { char name[64]; char number[32]; char email[64]; } Contact;
static Contact g_contacts[256];
static int g_count = 0;

static void contacts_save_cb(GtkButton *b, gpointer d);

static void load_contacts(void) {
    { GtkWidget *child;
      while ((child = gtk_widget_get_first_child(GTK_WIDGET(list_box))))
        gtk_list_box_remove(GTK_LIST_BOX(list_box), GTK_LIST_BOX_ROW(child)); }
    char path[256]; snprintf(path, sizeof(path), "%s/.config/wjzos/contacts.json", g_get_home_dir() ?: "/root");
    FILE *f = fopen(path, "r");
    if (!f) {
        GtkWidget *l = gtk_label_new("暂无联系人\n点击右上角 + 添加");
        gtk_widget_add_css_class(l, "dim-label"); gtk_widget_set_margin_top(l, 24);
        gtk_list_box_append(GTK_LIST_BOX(list_box), l); return;
    }
    /* 简单 JSON 解析 */
    char buf[65536]; size_t n = fread(buf, 1, sizeof(buf)-1, f); buf[n] = 0; fclose(f);
    g_count = 0;
    char *p = buf;
    while ((p = strstr(p, "\"name\"")) && g_count < 256) {
        p = strchr(p, ':'); if (!p) break; p++;
        while (*p == ' ' || *p == '"') p++;
        char *e = strchr(p, '"'); if (!e) break;
        strncpy(g_contacts[g_count].name, p, e-p < 63 ? e-p : 63);
        p = e + 1;
        p = strstr(p, "\"number\"");
        if (p) { p = strchr(p, ':'); if (p) { p++; while (*p == ' ' || *p == '"') p++;
            e = strchr(p, '"'); if (e) { strncpy(g_contacts[g_count].number, p, e-p < 31 ? e-p : 31); }}}
        g_count++;
    }
    for (int i = 0; i < g_count; i++) {
        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), g_contacts[i].name);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), g_contacts[i].number);
        adw_action_row_set_icon_name(ADW_ACTION_ROW(row), "avatar-default-symbolic");
        adw_action_row_set_activatable(ADW_ACTION_ROW(row), TRUE);
        gtk_list_box_append(GTK_LIST_BOX(list_box), row);
    }
}
static void contacts_save_cb(GtkButton *b, gpointer d) {
    GtkWidget **w = d;
    const char *name = gtk_editable_get_text(GTK_EDITABLE(w[0]));
    const char *num = gtk_editable_get_text(GTK_EDITABLE(w[1]));
    if (*name && *num) {
        /* 追加到文件 */
        char path[256]; snprintf(path, sizeof(path), "%s/.config/wjzos/contacts.json", g_get_home_dir() ?: "/root");
        FILE *f = fopen(path, "a"); if (f) { fprintf(f, "{\"name\":\"%s\",\"number\":\"%s\"}\n", name, num); fclose(f); }
        wjz_log_file_op("add_contact", name);
        adw_dialog_close(ADW_DIALOG(gtk_widget_get_ancestor(GTK_WIDGET(b), ADW_TYPE_DIALOG)));
        load_contacts();
    }
}

static void on_add(GtkButton *btn, gpointer data) {
    GtkWidget *win = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_WINDOW);
    AdwDialog *dlg = adw_dialog_new(); adw_dialog_set_title(dlg, "添加联系人");
    adw_dialog_set_content_width(dlg, 300);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);
    GtkWidget *name_e = gtk_entry_new(); gtk_entry_set_placeholder_text(GTK_ENTRY(name_e), "姓名");
    GtkWidget *num_e = gtk_entry_new(); gtk_entry_set_placeholder_text(GTK_ENTRY(num_e), "电话号码");
    gtk_entry_set_input_purpose(GTK_ENTRY(num_e), GTK_INPUT_PURPOSE_PHONE);
    gtk_box_append(GTK_BOX(box), name_e); gtk_box_append(GTK_BOX(box), num_e);
    GtkWidget *save_btn = gtk_button_new_with_label("保存");
    gtk_widget_add_css_class(save_btn, "suggested-action");
    GtkWidget *contact_widgets[2] = {name_e, num_e};
    g_signal_connect(save_btn, "clicked", G_CALLBACK(contacts_save_cb), contact_widgets);
    gtk_box_append(GTK_BOX(box), save_btn);
    adw_dialog_set_child(dlg, box); adw_dialog_present(dlg, win);
}
static void activate(GtkApplication *app, gpointer data) {
    wjz_log_app_open("contacts");
    GtkWidget *win = adw_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "联系人");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 600);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 16); gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *title = gtk_label_new("联系人"); gtk_widget_set_hexpand(title, TRUE);
    gtk_label_set_xalign(GTK_LABEL(title), 0); gtk_box_append(GTK_BOX(header), title);
    GtkWidget *add_btn = gtk_button_new_from_icon_name("list-add-symbolic");
    g_signal_connect(add_btn, "clicked", G_CALLBACK(on_add), NULL);
    gtk_box_append(GTK_BOX(header), add_btn); gtk_box_append(GTK_BOX(box), header);
    search_entry = gtk_search_entry_new();
    gtk_box_append(GTK_BOX(box), search_entry);
    list_box = gtk_list_box_new(); gtk_widget_add_css_class(list_box, "boxed-list");
    gtk_widget_set_vexpand(list_box, TRUE); gtk_box_append(GTK_BOX(box), list_box);
    load_contacts();
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}
int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
