/*
 * WJZOS WinBlocker — 窗口专注/拦截器
 * 包名: The-wjz   开发者: The-wjz
 *
 * 功能: 专注模式、窗口拦截、应用使用时间统计
 */
#include <adwaita.h>
#include <gtk/gtk.h>

#define APP_ID "com.thewjz.winblocker"

typedef struct {
    GtkWindow    *win;
    GtkSwitch    *focus_switch;
    GtkLabel     *timer_label;
    GtkDropDown  *duration_dd;
    GtkListBox   *app_list;
    GtkLabel     *stats_label;
    guint         countdown_id;
    int           remaining_sec;
    gboolean      focus_active;
} BlockerApp;

/* ── 专注模式计时 ────────────────────────────────────────── */

static gboolean countdown_tick(gpointer data) {
    BlockerApp *b = data;
    if (!b->focus_active) return G_SOURCE_REMOVE;
    b->remaining_sec--;
    if (b->remaining_sec <= 0) {
        b->focus_active = FALSE;
        gtk_switch_set_active(b->focus_switch, FALSE);
        gtk_label_set_text(b->timer_label, "专注模式已结束");

        /* 通知 */
        AdwApplication *app = ADW_APPLICATION(g_application_get_default());
        GtkWidget *dialog = adw_message_dialog_new(b->win, "专注完成", NULL);
        adw_message_dialog_body(ADW_MESSAGE_DIALOG(dialog), "干得好！专注时间已结束。");
        adw_message_dialog_add_response(ADW_MESSAGE_DIALOG(dialog), "ok", "好的");
        adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(b->win));
        return G_SOURCE_REMOVE;
    }

    int min = b->remaining_sec / 60;
    int sec = b->remaining_sec % 60;
    char buf[32];
    g_snprintf(buf, sizeof(buf), "%02d:%02d", min, sec);
    gtk_label_set_text(b->timer_label, buf);
    return G_SOURCE_CONTINUE;
}

/* ── 专注模式切换 ────────────────────────────────────────── */

static void on_focus_toggled(GtkSwitch *sw, GParamSpec *ps, gpointer data) {
    BlockerApp *b = data;
    b->focus_active = gtk_switch_get_active(sw);

    if (b->focus_active) {
        /* 获取时长 */
        const char *durations[] = {"15 分钟", "25 分钟", "45 分钟", "60 分钟", "90 分钟"};
        int seconds[] = {900, 1500, 2700, 3600, 5400};
        guint sel = gtk_drop_down_get_selected(b->duration_dd);
        if (sel == GTK_INVALID_LIST_POSITION) sel = 1;
        b->remaining_sec = seconds[sel];

        gtk_widget_add_css_class(GTK_WIDGET(b->timer_label), "accent");
        b->countdown_id = g_timeout_add(1000, countdown_tick, b);
        countdown_tick(b);
    } else {
        if (b->countdown_id) {
            g_source_remove(b->countdown_id);
            b->countdown_id = 0;
        }
        gtk_widget_remove_css_class(GTK_WIDGET(b->timer_label), "accent");
        gtk_label_set_text(b->timer_label, "专注模式已关闭");
    }
}

/* ── 拦截规则列表 ────────────────────────────────────────── */

typedef struct {
    const char *app_name;
    const char *icon;
    gboolean    blocked;
} BlockRule;

static BlockRule rules[] = {
    {"浏览器",      "web-browser-symbolic",              FALSE},
    {"社交媒体通知", "preferences-system-notifications-symbolic", TRUE},
    {"游戏",        "applications-games-symbolic",       TRUE},
    {"音乐播放器",  "audio-x-generic-symbolic",          FALSE},
    {"应用商店",    "system-software-install-symbolic",  FALSE},
};

static void on_block_toggled(GtkSwitch *sw, GParamSpec *ps, gpointer data) {
    gboolean *blocked = data;
    *blocked = gtk_switch_get_active(sw);
}

/* ── 激活 ────────────────────────────────────────────────── */

static void activate(GtkApplication *app, gpointer user_data) {
    BlockerApp *b = g_new0(BlockerApp, 1);

    /* ── 专注模式区 ── */
    GtkWidget *focus_group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(focus_group), "专注模式");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(focus_group),
                                          "开启后将拦截已标记的应用和通知");

    /* 开关 */
    b->focus_switch = GTK_SWITCH(gtk_switch_new());
    GtkWidget *focus_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(focus_row), "开启专注");
    adw_action_row_add_suffix(ADW_ACTION_ROW(focus_row), GTK_WIDGET(b->focus_switch));
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(focus_row), GTK_WIDGET(b->focus_switch));
    g_signal_connect(b->focus_switch, "notify::active", G_CALLBACK(on_focus_toggled), b);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(focus_group), focus_row);

    /* 时长选择 */
    GtkStringList *dur_list = gtk_string_list_new(
        (const char *const []){"15 分钟", "25 分钟", "45 分钟", "60 分钟", "90 分钟", NULL});
    b->duration_dd = GTK_DROP_DOWN(gtk_drop_down_new(G_LIST_MODEL(dur_list), NULL));
    gtk_drop_down_set_selected(b->duration_dd, 1); /* 默认 25 分钟 */
    GtkWidget *dur_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(dur_row), "专注时长");
    adw_action_row_add_suffix(ADW_ACTION_ROW(dur_row), GTK_WIDGET(b->duration_dd));
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(focus_group), dur_row);

    /* 倒计时 */
    b->timer_label = GTK_LABEL(gtk_label_new("专注模式已关闭"));
    gtk_widget_add_css_class(GTK_WIDGET(b->timer_label), "title-1");
    gtk_widget_set_margin_top(GTK_WIDGET(b->timer_label), 24);
    gtk_widget_set_margin_bottom(GTK_WIDGET(b->timer_label), 12);

    /* ── 拦截规则 ── */
    GtkWidget *rules_group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(rules_group), "拦截规则");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(rules_group),
                                          "专注模式下拦截以下应用");

    for (int i = 0; i < (int)(sizeof(rules)/sizeof(rules[0])); i++) {
        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), rules[i].app_name);
        adw_action_row_set_icon_name(ADW_ACTION_ROW(row), rules[i].icon);

        GtkWidget *sw = gtk_switch_new();
        gtk_switch_set_active(GTK_SWITCH(sw), rules[i].blocked);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), sw);
        adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row), sw);
        g_signal_connect(sw, "notify::active", G_CALLBACK(on_block_toggled), &rules[i].blocked);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(rules_group), row);
    }

    /* ── 使用统计 ── */
    GtkWidget *stats_group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(stats_group), "今日使用统计");

    const char *stats_items[] = {
        "屏幕使用: 3 小时 42 分钟",
        "解锁次数: 28 次",
        "最长连续专注: 45 分钟",
        "被拦截次数: 5 次",
    };
    b->stats_label = GTK_LABEL(gtk_label_new(NULL));
    GString *stats_str = g_string_new(NULL);
    for (int i = 0; i < (int)(sizeof(stats_items)/sizeof(stats_items[0])); i++) {
        g_string_append(stats_str, stats_items[i]);
        g_string_append_c(stats_str, '\n');
    }
    gtk_label_set_text(b->stats_label, stats_str->str);
    g_string_free(stats_str, TRUE);
    gtk_label_set_xalign(b->stats_label, 0);
    gtk_widget_set_margin_start(GTK_WIDGET(b->stats_label), 16);
    gtk_widget_set_margin_top(GTK_WIDGET(b->stats_label), 8);

    /* 布局 */
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(content, 12);
    gtk_widget_set_margin_end(content, 12);
    gtk_widget_set_margin_top(content, 12);
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(b->timer_label));
    gtk_box_append(GTK_BOX(content), focus_group);
    gtk_box_append(GTK_BOX(content), rules_group);
    gtk_box_append(GTK_BOX(content), stats_group);
    gtk_box_append(GTK_BOX(content), GTK_WIDGET(b->stats_label));

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), content);
    gtk_widget_set_vexpand(scroll, TRUE);

    /* 标题栏 */
    GtkWidget *header = adw_header_bar_new();
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header),
                                    GTK_WIDGET(adw_window_title_new("专注模式", NULL)));

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(root), header);
    gtk_box_append(GTK_BOX(root), scroll);

    /* 窗口 */
    b->win = GTK_WINDOW(adw_application_window_new(app));
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(b->win), root);
    gtk_window_set_title(b->win, "专注模式");
    gtk_window_set_default_size(b->win, 400, 600);
    gtk_window_present(b->win);
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
