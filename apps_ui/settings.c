/*
 * settings.c — WJZOS 系统设置 (美化版)
 * Material Design 风格，圆角卡片，分组列表，动画过渡
 */
#include <gtk/gtk.h>
#include <adwaita.h>
#include "wjzhal.h"

/* ═══════════ 主题色 ═══════════ */
#define ACCENT_BLUE   "#7EB8FF"
#define ACCENT_GREEN  "#00FF80"
#define CARD_RADIUS   "16px"
#define CARD_PADDING  "12px 16px"
#define CARD_BG       "@card_bg_color"
#define ICON_SIZE     48

/* ═══════════ 自定义 CSS ═══════════ */
static const char *SETTINGS_CSS = "
.settings-window {
    background-color: @theme_bg_color;
}
.settings-header {
    font-size: 28px;
    font-weight: 700;
    padding: 24px 20px 8px;
    color: @theme_fg_color;
}
.settings-card {
    background-color: @card_bg_color;
    border-radius: 16px;
    padding: 0;
    margin: 4px 16px;
    box-shadow: 0 1px 3px rgba(0,0,0,0.08);
}
.settings-card:hover {
    box-shadow: 0 2px 8px rgba(0,0,0,0.12);
}
.settings-row {
    padding: 14px 16px;
    min-height: 56px;
}
.settings-row:first-child {
    border-radius: 16px 16px 0 0;
}
.settings-row:last-child {
    border-radius: 0 0 16px 16px;
}
.settings-row:only-child {
    border-radius: 16px;
}
.settings-row-icon {
    font-size: 28px;
    min-width: 48px;
    min-height: 48px;
    border-radius: 12px;
    margin-right: 14px;
}
.settings-row-title {
    font-size: 16px;
    font-weight: 600;
    color: @theme_fg_color;
}
.settings-row-subtitle {
    font-size: 13px;
    color: @theme_fg_color;
    opacity: 0.6;
    margin-top: 2px;
}
.settings-section-label {
    font-size: 13px;
    font-weight: 600;
    color: @theme_fg_color;
    opacity: 0.5;
    padding: 20px 20px 6px;
    text-transform: uppercase;
    letter-spacing: 1px;
}
.settings-search {
    margin: 8px 16px 12px;
    border-radius: 12px;
    min-height: 44px;
    font-size: 15px;
}
.settings-switch {
    border-radius: 16px;
}
.settings-battery-bar {
    min-height: 6px;
    border-radius: 3px;
    background-color: alpha(@accent_bg_color, 0.2);
}
.settings-battery-fill {
    border-radius: 3px;
    background-color: " ACCENT_GREEN ";
}
.settings-profile-card {
    background: linear-gradient(135deg, " ACCENT_BLUE ", #5A9AE6);
    border-radius: 16px;
    padding: 20px;
    margin: 4px 16px;
    color: white;
}
.settings-profile-name {
    font-size: 20px;
    font-weight: 700;
    color: white;
}
.settings-profile-sub {
    font-size: 13px;
    color: alpha(white, 0.8);
}
";

/* ═══════════ 设置项数据 ═══════════ */
typedef struct {
    const char *icon;
    const char *title;
    const char *subtitle;
    const char *icon_color;
    bool has_switch;
    bool switch_state;
} SettingItem;

static SettingItem network_items[] = {
    {"📶", "Wi-Fi",        "已连接: Home-5G",     "#7EB8FF", true, true},
    {"🔵", "蓝牙",         "已开启，2 个设备",     "#5C8DFF", true, true},
    {"🌐", "移动网络",     "中国移动 4G",          "#FF9933", true, true},
    {"📡", "热点",         "未开启",               "#FF6680", true, false},
    {"✈️", "飞行模式",     "关闭",                 "#999999", true, false},
};

static SettingItem display_items[] = {
    {"🔆", "亮度",         "80%",                  "#FFD700", false, false},
    {"🌙", "深色模式",     "跟随系统",             "#7EB8FF", true, false},
    {"🔤", "字体大小",     "中等",                 "#E080FF", false, false},
    {"🖼️", "壁纸",         "默认",                 "#4DCCE6", false, false},
    {"⏱️", "自动锁屏",     "30 秒",                "#FF9933", false, false},
};

static SettingItem sound_items[] = {
    {"🔊", "媒体音量",     "60%",                  "#00FF80", false, false},
    {"🔔", "铃声",         "默认",                 "#FF6680", false, false},
    {"📳", "振动",         "开启",                 "#E080FF", true, true},
    {"🔇", "静音模式",     "关闭",                 "#999999", true, false},
};

static SettingItem system_items[] = {
    {"🔋", "电池",         "78% · 预计 5 小时",    ACCENT_GREEN, false, false},
    {"📦", "存储",         "已用 32GB / 128GB",    "#FF9933", false, false},
    {"🧠", "内存",         "已用 2.1GB / 4GB",     "#5C8DFF", false, false},
    {"🔄", "系统更新",     "已是最新版本",          ACCENT_GREEN, false, false},
    {"📍", "定位",         "开启",                 "#FF6680", true, true},
    {"🔐", "安全",         "指纹 + 密码",          "#7EB8FF", false, false},
    {"🤖", "AI 助手",      "GPT-4o",               "#E080FF", false, false},
    {"📋", "权限管理",     "管理应用权限",          "#999999", false, false},
    {"🌐", "语言",         "简体中文",             "#4DCCE6", false, false},
    {"📅", "日期和时间",   "自动设置",             "#FF9933", true, true},
    {"♿", "无障碍",       "关闭",                 "#999999", false, false},
    {"ℹ️", "关于手机",     "WJZOS 0.1.3",          "#7EB8FF", false, false},
};

/* ═══════════ 创建设置行 ═══════════ */
static GtkWidget *create_setting_row(const SettingItem *item) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(row, "settings-row");
    gtk_widget_set_valign(row, GTK_ALIGN_CENTER);

    /* 图标 */
    GtkWidget *icon_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(icon_box, "settings-row-icon");
    char icon_css[256];
    snprintf(icon_css, sizeof(icon_css),
        "background-color: alpha(%s, 0.15); color: %s;",
        item->icon_color, item->icon_color);
    GtkCssProvider *prov = gtk_css_provider_new();
    gtk_css_provider_load_from_data(prov, icon_css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(icon_box),
        GTK_STYLE_PROVIDER(prov), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(prov);

    GtkWidget *icon_label = gtk_label_new(item->icon);
    gtk_label_set_xalign(GTK_LABEL(icon_label), 0.5);
    gtk_box_append(GTK_BOX(icon_box), icon_label);
    gtk_box_append(GTK_BOX(row), icon_box);

    /* 文本 */
    GtkWidget *text_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(text_box, TRUE);
    gtk_widget_set_valign(text_box, GTK_ALIGN_CENTER);

    GtkWidget *title = gtk_label_new(item->title);
    gtk_widget_add_css_class(title, "settings-row-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_box_append(GTK_BOX(text_box), title);

    if (item->subtitle) {
        GtkWidget *sub = gtk_label_new(item->subtitle);
        gtk_widget_add_css_class(sub, "settings-row-subtitle");
        gtk_label_set_xalign(GTK_LABEL(sub), 0);
        gtk_box_append(GTK_BOX(text_box), sub);
    }
    gtk_box_append(GTK_BOX(row), text_box);

    /* 右侧控件 */
    if (item->has_switch) {
        GtkWidget *sw = gtk_switch_new();
        gtk_switch_set_active(GTK_SWITCH(sw), item->switch_state);
        gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
        gtk_widget_add_css_class(sw, "settings-switch");
        gtk_box_append(GTK_BOX(row), sw);
    } else {
        GtkWidget *arrow = gtk_label_new("›");
        gtk_widget_set_opacity(arrow, 0.3);
        gtk_widget_set_valign(arrow, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(row), arrow);
    }

    return row;
}

/* ═══════════ 创建分组卡片 ═══════════ */
static GtkWidget *create_card(SettingItem *items, int count) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(card, "settings-card");

    for (int i = 0; i < count; i++) {
        GtkWidget *row = create_setting_row(&items[i]);
        if (i < count - 1) {
            /* 分隔线 */
            GtkWidget *sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
            gtk_widget_set_margin_start(sep, 78);
            gtk_widget_set_margin_end(sep, 16);
            gtk_box_append(GTK_BOX(card), row);
            gtk_box_append(GTK_BOX(card), sep);
        } else {
            gtk_box_append(GTK_BOX(card), row);
        }
    }

    return card;
}

/* ═══════════ 创建电池卡片 ═══════════ */
static GtkWidget *create_battery_card(void) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(card, "settings-card");

    int pct = wjz_hal_battery_pct();
    bool charging = wjz_hal_battery_charging();
    if (pct < 0) pct = 78;

    /* 顶部行 */
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(row, "settings-row");

    GtkWidget *icon_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(icon_box, "settings-row-icon");
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p,
        "background-color: alpha(" ACCENT_GREEN ", 0.15); color: " ACCENT_GREEN ";", -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(icon_box),
        GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
    GtkWidget *icon = gtk_label_new(charging ? "⚡" : "🔋");
    gtk_box_append(GTK_BOX(icon_box), icon);
    gtk_box_append(GTK_BOX(row), icon_box);

    GtkWidget *text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(text, TRUE);
    GtkWidget *title = gtk_label_new("电池");
    gtk_widget_add_css_class(title, "settings-row-title");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    char sub_text[64];
    snprintf(sub_text, sizeof(sub_text), "%d%% · %s", pct,
             charging ? "充电中" : "预计 5 小时");
    GtkWidget *sub = gtk_label_new(sub_text);
    gtk_widget_add_css_class(sub, "settings-row-subtitle");
    gtk_label_set_xalign(GTK_LABEL(sub), 0);
    gtk_box_append(GTK_BOX(text), title);
    gtk_box_append(GTK_BOX(text), sub);
    gtk_box_append(GTK_BOX(row), text);
    gtk_box_append(GTK_BOX(card), row);

    /* 电池进度条 */
    GtkWidget *bar_outer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_margin_start(bar_outer, 78);
    gtk_widget_set_margin_end(bar_outer, 16);
    gtk_widget_set_margin_bottom(bar_outer, 16);
    gtk_widget_add_css_class(bar_outer, "settings-battery-bar");

    GtkWidget *bar_fill = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(bar_fill, TRUE);
    char fill_css[128];
    snprintf(fill_css, sizeof(fill_css),
        "min-width: %d%%; background-color: %s; border-radius: 3px;",
        pct, pct > 20 ? ACCENT_GREEN : "#FF4444");
    GtkCssProvider *fp = gtk_css_provider_new();
    gtk_css_provider_load_from_data(fp, fill_css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(bar_fill),
        GTK_STYLE_PROVIDER(fp), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(fp);
    gtk_box_append(GTK_BOX(bar_outer), bar_fill);
    gtk_box_append(GTK_BOX(card), bar_outer);

    return card;
}

/* ═══════════ 创建用户资料卡片 ═══════════ */
static GtkWidget *create_profile_card(void) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_widget_add_css_class(card, "settings-profile-card");

    /* 头像 */
    GtkWidget *avatar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    char avatar_css[] =
        "min-width: 56px; min-height: 56px; border-radius: 28px;"
        "background-color: alpha(white, 0.25);";
    GtkCssProvider *ap = gtk_css_provider_new();
    gtk_css_provider_load_from_data(ap, avatar_css, -1);
    gtk_style_context_add_provider(gtk_widget_get_style_context(avatar),
        GTK_STYLE_PROVIDER(ap), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(ap);
    GtkWidget *avatar_text = gtk_label_new("👤");
    gtk_label_set_xalign(GTK_LABEL(avatar_text), 0.5);
    gtk_box_append(GTK_BOX(avatar), avatar_text);
    gtk_box_append(GTK_BOX(card), avatar);

    /* 用户信息 */
    GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_valign(info, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(info, TRUE);

    const char *hostname = wjz_hal_hostname();
    GtkWidget *name = gtk_label_new(hostname);
    gtk_widget_add_css_class(name, "settings-profile-name");
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_box_append(GTK_BOX(info), name);

    GtkWidget *sub = gtk_label_new("WJZOS 0.1.3 · aarch64");
    gtk_widget_add_css_class(sub, "settings-profile-sub");
    gtk_label_set_xalign(GTK_LABEL(sub), 0);
    gtk_box_append(GTK_BOX(info), sub);

    gtk_box_append(GTK_BOX(card), info);

    /* 箭头 */
    GtkWidget *arrow = gtk_label_new("›");
    gtk_widget_set_opacity(arrow, 0.6);
    gtk_widget_set_valign(arrow, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(card), arrow);

    return card;
}

/* ═══════════ 创建搜索栏 ═══════════ */
static GtkWidget *create_search_bar(void) {
    GtkWidget *search = gtk_search_entry_new();
    gtk_widget_add_css_class(search, "settings-search");
    gtk_placeholder_text_set_text(gtk_search_entry_get_placeholder_entry(
        GTK_SEARCH_ENTRY(search)), "搜索设置…");
    return search;
}

/* ═══════════ 分组标题 ═══════════ */
static GtkWidget *section_label(const char *text) {
    GtkWidget *label = gtk_label_new(text);
    gtk_widget_add_css_class(label, "settings-section-label");
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    return label;
}

/* ═══════════ 主窗口 ═══════════ */
static GtkWidget *create_settings_window(void) {
    AdwApplicationWindow *win = ADW_APPLICATION_WINDOW(
        adw_application_window_new(NULL));

    /* CSS */
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, SETTINGS_CSS, -1);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    /* 主滚动容器 */
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
        GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);

    GtkWidget *main_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(main_box, "settings-window");

    /* 标题 */
    GtkWidget *header = gtk_label_new("设置");
    gtk_widget_add_css_class(header, "settings-header");
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(main_box), header);

    /* 搜索 */
    gtk_box_append(GTK_BOX(main_box), create_search_bar());

    /* 用户资料 */
    gtk_box_append(GTK_BOX(main_box), create_profile_card());

    /* 网络 */
    gtk_box_append(GTK_BOX(main_box), section_label("网络和连接"));
    gtk_box_append(GTK_BOX(main_box),
        create_card(network_items, G_N_ELEMENTS(network_items)));

    /* 显示 */
    gtk_box_append(GTK_BOX(main_box), section_label("显示"));
    gtk_box_append(GTK_BOX(main_box),
        create_card(display_items, G_N_ELEMENTS(display_items)));

    /* 声音 */
    gtk_box_append(GTK_BOX(main_box), section_label("声音和振动"));
    gtk_box_append(GTK_BOX(main_box),
        create_card(sound_items, G_N_ELEMENTS(sound_items)));

    /* 电池 */
    gtk_box_append(GTK_BOX(main_box), section_label("电池"));
    gtk_box_append(GTK_BOX(main_box), create_battery_card());

    /* 系统 */
    gtk_box_append(GTK_BOX(main_box), section_label("系统"));
    gtk_box_append(GTK_BOX(main_box),
        create_card(system_items, G_N_ELEMENTS(system_items)));

    /* 底部间距 */
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_size_request(spacer, -1, 32);
    gtk_box_append(GTK_BOX(main_box), spacer);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), main_box);
    gtk_window_set_child(GTK_WINDOW(win), scroll);

    gtk_window_set_title(GTK_WINDOW(win), "设置");
    gtk_window_set_default_size(GTK_WINDOW(win), 400, 800);

    return GTK_WIDGET(win);
}

int main(int argc, char *argv[]) {
    adw_init();
    GtkWidget *win = create_settings_window();
    gtk_window_present(GTK_WINDOW(win));
    return 0;
}
