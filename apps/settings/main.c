/*
 * WJZOS Settings — 系统设置（含字体工坊）
 * 包名: The-wjz   开发者: The-wjz
 */
#include <adwaita.h>
#include <gtk/gtk.h>
#include <fontconfig/fontconfig.h>
#include <json-glib/json-glib.h>
#include "wjz-log.h"

#define APP_ID "com.thewjz.settings"

/* ── Wi-Fi ───────────────────────────────────────────────── */

static GtkWidget *build_wifi_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);

    GtkWidget *sw = gtk_switch_new();
    GtkWidget *row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Wi-Fi");
    adw_action_row_add_suffix(ADW_ACTION_ROW(row), sw);
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row), sw);
    gtk_box_append(GTK_BOX(box), row);

    GtkWidget *info = gtk_label_new("扫描可用网络中…");
    gtk_label_set_xalign(GTK_LABEL(info), 0);
    gtk_widget_add_css_class(info, "dim-label");
    gtk_box_append(GTK_BOX(box), info);

    return box;
}

/* ── 蓝牙 ───────────────────────────────────────────────── */

static GtkWidget *build_bt_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);

    GtkWidget *sw = gtk_switch_new();
    GtkWidget *row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "蓝牙");
    adw_action_row_add_suffix(ADW_ACTION_ROW(row), sw);
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row), sw);
    gtk_box_append(GTK_BOX(box), row);

    return box;
}

/* ── 显示 ───────────────────────────────────────────────── */

static gboolean on_dark_mode_set(GtkSwitch *sw, gboolean state, gpointer data) {
    AdwStyleManager *mgr = adw_style_manager_get_default();
    adw_style_manager_set_color_scheme(mgr,
        state ? ADW_COLOR_SCHEME_FORCE_DARK : ADW_COLOR_SCHEME_FORCE_LIGHT);
    return FALSE;
}

static GtkWidget *build_display_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);

    GtkWidget *brightness_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(brightness_row), "亮度");
    GtkWidget *scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 10, 100, 5);
    gtk_range_set_value(GTK_RANGE(scale), 80);
    gtk_widget_set_size_request(scale, 200, -1);
    adw_action_row_add_suffix(ADW_ACTION_ROW(brightness_row), scale);
    gtk_box_append(GTK_BOX(box), brightness_row);

    GtkWidget *dark_sw = gtk_switch_new();
    GtkWidget *dark_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(dark_row), "深色模式");
    adw_action_row_add_suffix(ADW_ACTION_ROW(dark_row), dark_sw);
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(dark_row), dark_sw);
    gtk_box_append(GTK_BOX(box), dark_row);
    g_signal_connect(dark_sw, "state-set", G_CALLBACK(on_dark_mode_set), NULL);

    GtkWidget *lock_sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(lock_sw), TRUE);
    GtkWidget *lock_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(lock_row), "自动锁屏");
    adw_action_row_add_suffix(ADW_ACTION_ROW(lock_row), lock_sw);
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(lock_row), lock_sw);
    gtk_box_append(GTK_BOX(box), lock_row);

    return box;
}

/* ── 声音 ───────────────────────────────────────────────── */

static GtkWidget *build_sound_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);

    GtkWidget *vol_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(vol_row), "音量");
    GtkWidget *vol = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 100, 5);
    gtk_range_set_value(GTK_RANGE(vol), 70);
    gtk_widget_set_size_request(vol, 200, -1);
    adw_action_row_add_suffix(ADW_ACTION_ROW(vol_row), vol);
    gtk_box_append(GTK_BOX(box), vol_row);

    GtkWidget *ring_sw = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(ring_sw), TRUE);
    GtkWidget *ring_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ring_row), "铃声");
    adw_action_row_add_suffix(ADW_ACTION_ROW(ring_row), ring_sw);
    gtk_box_append(GTK_BOX(box), ring_row);

    return box;
}

/* ── 电池 ───────────────────────────────────────────────── */

static GtkWidget *build_battery_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);

    GtkWidget *level_bar = gtk_level_bar_new_for_interval(0, 100);
    gtk_level_bar_set_value(GTK_LEVEL_BAR(level_bar), 75);
    GtkWidget *row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "电池电量");
    adw_action_row_add_suffix(ADW_ACTION_ROW(row), level_bar);
    gtk_box_append(GTK_BOX(box), row);

    GtkWidget *info = gtk_label_new("状态: 充电中 · 预计 2 小时充满");
    gtk_label_set_xalign(GTK_LABEL(info), 0);
    gtk_widget_add_css_class(info, "dim-label");
    gtk_box_append(GTK_BOX(box), info);

    return box;
}

/* ── 字体工坊（内置） ───────────────────────────────────── */

typedef struct {
    GtkTextView   *preview_text;
    GtkDropDown   *font_dropdown;
    GtkSpinButton *size_spin;
    GtkSwitch     *bold_switch;
    GtkSwitch     *italic_switch;
    GtkLabel      *info_label;
} FontState;

static FontState g_font;

static void font_update_preview(FontState *f) {
    guint sel = gtk_drop_down_get_selected(f->font_dropdown);
    if (sel == GTK_INVALID_LIST_POSITION) return;
    GtkStringList *sl = GTK_STRING_LIST(gtk_drop_down_get_model(f->font_dropdown));
    const char *family = gtk_string_list_get_string(sl, sel);
    int size = gtk_spin_button_get_value_as_int(f->size_spin);
    gboolean bold = gtk_switch_get_active(f->bold_switch);
    gboolean italic = gtk_switch_get_active(f->italic_switch);

    PangoAttrList *attrs = pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_family_new(family));
    pango_attr_list_insert(attrs, pango_attr_size_new(size * PANGO_SCALE));
    if (bold)   pango_attr_list_insert(attrs, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    if (italic) pango_attr_list_insert(attrs, pango_attr_style_new(PANGO_STYLE_ITALIC));
    gtk_text_view_set_attributes(f->preview_text, attrs);
    pango_attr_list_unref(attrs);

    char info[256];
    g_snprintf(info, sizeof(info), "%s %s%s %dpx",
               family, bold ? "粗体 " : "", italic ? "斜体 " : "", size);
    gtk_label_set_text(f->info_label, info);
}

static void on_font_changed(GtkDropDown *dd, GParamSpec *ps, gpointer data) {
    font_update_preview(&g_font);
}
static void on_font_size_changed(GtkSpinButton *sp, gpointer data) {
    font_update_preview(&g_font);
}
static void on_font_bold_toggled(GtkSwitch *sw, GParamSpec *ps, gpointer data) {
    font_update_preview(&g_font);
}
static void on_font_italic_toggled(GtkSwitch *sw, GParamSpec *ps, gpointer data) {
    font_update_preview(&g_font);
}

static void on_font_export(GtkButton *btn, gpointer data) {
    guint sel = gtk_drop_down_get_selected(g_font.font_dropdown);
    if (sel == GTK_INVALID_LIST_POSITION) return;
    GtkStringList *sl = GTK_STRING_LIST(gtk_drop_down_get_model(g_font.font_dropdown));
    const char *family = gtk_string_list_get_string(sl, sel);

    char path[512];
    g_snprintf(path, sizeof(path), "%s/.config/fontconfig/conf.d/99-wjzos.conf", g_get_home_dir());
    char *dir = g_path_get_dirname(path);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);

    FILE *fp = fopen(path, "w");
    if (fp) {
        fprintf(fp,
            "<?xml version=\"1.0\"?>\n"
            "<!DOCTYPE fontconfig SYSTEM \"fonts.dtd\">\n"
            "<fontconfig>\n"
            "  <alias><family>sans-serif</family><prefer><family>%s</family></prefer></alias>\n"
            "  <alias><family>monospace</family><prefer><family>%s</family></prefer></alias>\n"
            "</fontconfig>\n", family, family);
        fclose(fp);
        GtkWidget *dlg = adw_message_dialog_new(
            GTK_WINDOW(gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_WINDOW)),
            "已导出", NULL);
        adw_message_dialog_body(ADW_MESSAGE_DIALOG(dlg), "字体配置已保存\n~/.config/fontconfig/conf.d/99-wjzos.conf");
        adw_message_dialog_add_response(ADW_MESSAGE_DIALOG(dlg), "ok", "好的");
        adw_dialog_present(ADW_DIALOG(dlg), GTK_WIDGET(btn));
    }
}

static GtkWidget *build_font_page(void) {
    memset(&g_font, 0, sizeof(g_font));

    /* 预览文本 */
    g_font.preview_text = GTK_TEXT_VIEW(gtk_text_view_new());
    gtk_text_view_set_wrap_mode(g_font.preview_text, GTK_WRAP_WORD_CHAR);
    GtkTextBuffer *buf = gtk_text_view_get_buffer(g_font.preview_text);
    gtk_text_buffer_set_text(buf,
        "WJZOS 字体工坊\n"
        "The quick brown fox jumps over the lazy dog.\n"
        "敏捷的棕色狐狸跳过了懒狗。\n"
        "ABCDEFGHIJKLM 0123456789 !@#$%", -1);
    gtk_widget_set_size_request(GTK_WIDGET(g_font.preview_text), -1, 160);

    GtkWidget *preview_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(preview_scroll), GTK_WIDGET(g_font.preview_text));
    gtk_widget_set_vexpand(preview_scroll, TRUE);

    /* 信息标签 */
    g_font.info_label = GTK_LABEL(gtk_label_new("字体预览"));
    gtk_widget_add_css_class(GTK_WIDGET(g_font.info_label), "dim-label");
    gtk_label_set_xalign(g_font.info_label, 0);

    /* 字体选择 */
    g_font.font_dropdown = GTK_DROP_DOWN(gtk_drop_down_new(NULL, NULL));
    FcPattern *pat = FcPatternCreate();
    FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, NULL);
    FcFontSet *fs = FcFontList(NULL, pat, os);
    FcPatternDestroy(pat); FcObjectSetDestroy(os);
    GTree *families = g_tree_new((GCompareFunc)g_ascii_strcasecmp);
    for (int i = 0; fs && i < fs->nfont; i++) {
        char *family = NULL;
        if (FcPatternGetString(fs->fonts[i], FC_FAMILY, 0, (FcChar8 **)&family) == FcResultMatch && family)
            if (!g_tree_lookup(families, family)) g_tree_insert(families, g_strdup(family), GINT_TO_POINTER(1));
    }
    if (fs) FcFontSetDestroy(fs);
    GtkStringList *font_list = gtk_string_list_new(NULL);
    GTreeIter iter; gboolean valid = g_tree_iter_first(&iter, families);
    while (valid) {
        gpointer key; g_tree_get(families, &iter, &key, NULL);
        gtk_string_list_append(font_list, key);
        valid = g_tree_iter_next(&iter, families);
    }
    g_tree_destroy(families);
    gtk_drop_down_set_model(g_font.font_dropdown, G_LIST_MODEL(font_list));
    g_signal_connect(g_font.font_dropdown, "notify::selected", G_CALLBACK(on_font_changed), NULL);

    GtkWidget *font_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(font_row), "字体");
    adw_action_row_add_suffix(ADW_ACTION_ROW(font_row), GTK_WIDGET(g_font.font_dropdown));

    /* 字号 */
    g_font.size_spin = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(8, 128, 1));
    gtk_spin_button_set_value(g_font.size_spin, 16);
    g_signal_connect(g_font.size_spin, "value-changed", G_CALLBACK(on_font_size_changed), NULL);
    GtkWidget *size_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(size_row), "字号 (px)");
    adw_action_row_add_suffix(ADW_ACTION_ROW(size_row), GTK_WIDGET(g_font.size_spin));

    /* 粗体 */
    g_font.bold_switch = GTK_SWITCH(gtk_switch_new());
    g_signal_connect(g_font.bold_switch, "notify::active", G_CALLBACK(on_font_bold_toggled), NULL);
    GtkWidget *bold_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(bold_row), "粗体");
    adw_action_row_add_suffix(ADW_ACTION_ROW(bold_row), GTK_WIDGET(g_font.bold_switch));
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(bold_row), GTK_WIDGET(g_font.bold_switch));

    /* 斜体 */
    g_font.italic_switch = GTK_SWITCH(gtk_switch_new());
    g_signal_connect(g_font.italic_switch, "notify::active", G_CALLBACK(on_font_italic_toggled), NULL);
    GtkWidget *italic_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(italic_row), "斜体");
    adw_action_row_add_suffix(ADW_ACTION_ROW(italic_row), GTK_WIDGET(g_font.italic_switch));
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(italic_row), GTK_WIDGET(g_font.italic_switch));

    /* 导出按钮 */
    GtkWidget *export_btn = gtk_button_new_with_label("导出字体配置");
    gtk_widget_add_css_class(export_btn, "suggested-action");
    gtk_widget_set_margin_top(export_btn, 12);
    g_signal_connect(export_btn, "clicked", G_CALLBACK(on_font_export), NULL);

    /* 设置组 */
    GtkWidget *group = adw_preferences_group_new();
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), font_row);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), size_row);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), bold_row);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), italic_row);

    /* 布局 */
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(g_font.info_label));
    gtk_box_append(GTK_BOX(box), preview_scroll);
    gtk_box_append(GTK_BOX(box), group);
    gtk_box_append(GTK_BOX(box), export_btn);

    return box;
}

/* ── 开发者模式 ─────────────────────────────────────────── */

static GtkWidget *build_developer_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);

    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title),
        "<span size='large' weight='bold'>🔧 开发者模式</span>");
    gtk_widget_set_margin_bottom(title, 12);
    gtk_box_append(GTK_BOX(box), title);

    const char *items[][2] = {
        {"ADB 调试", "已启用"},
        {"USB 调试", "已启用"},
        {"Root 权限", "已授予"},
        {"SELinux", "Permissive"},
        {"内核模块", "已加载 42 个"},
        {"系统日志", "/var/log/syslog"},
        {"性能监控", "htop / btop"},
        {"开发者选项", "全部可用"},
        {NULL, NULL}
    };
    for (int i = 0; items[i][0]; i++) {
        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), items[i][0]);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), items[i][1]);
        GtkWidget *sw = gtk_switch_new();
        gtk_switch_set_active(GTK_SWITCH(sw), TRUE);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), sw);
        adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row), sw);
        gtk_box_append(GTK_BOX(box), row);
    }

    GtkWidget *info = gtk_label_new("⚠️ 开发者模式已开启，请谨慎操作");
    gtk_widget_add_css_class(info, "warning");
    gtk_widget_set_margin_top(info, 12);
    gtk_box_append(GTK_BOX(box), info);

    return box;
}

/* ── 彩蛋状态机 ─────────────────────────────────────────── */

static struct {
    int system_clicks;
    int version_clicks;
    int nothing_clicks;
    gboolean stage2_ready;
} g_easter = {0};

/* ── 前向声明 ── */
static void show_password_dialog(GtkWidget *parent);
static void show_nothing_dialog_stage1(GtkWidget *parent);
static void show_nothing_dialog_stage2(GtkWidget *parent);

/* ── lambda 替代函数 ── */

static void on_nothing_click(GtkGestureClick *g, int n_press, double x, double y, gpointer ud) {
    (void)n_press; (void)x; (void)y;
    g_easter.nothing_clicks++;
    if (g_easter.nothing_clicks >= 3) {
        g_easter.nothing_clicks = 0;
        adw_dialog_close(ADW_DIALOG(ud));
        show_password_dialog(GTK_WIDGET(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g))));
    }
}

static void on_stage1_closed(AdwDialog *d, gpointer ud) {
    (void)d; (void)ud;
    g_easter.stage2_ready = TRUE;
}

static void on_system_row_activated(AdwActionRow *r, gpointer ud) {
    (void)ud;
    g_easter.system_clicks++;
    if (g_easter.system_clicks >= 3) {
        g_easter.system_clicks = 0;
        show_nothing_dialog_stage1(GTK_WIDGET(r));
    }
}

static void on_version_row_activated(AdwActionRow *r, gpointer ud) {
    (void)ud;
    if (!g_easter.stage2_ready) return;
    g_easter.version_clicks++;
    if (g_easter.version_clicks >= 3) {
        g_easter.version_clicks = 0;
        g_easter.nothing_clicks = 0;
        show_nothing_dialog_stage2(GTK_WIDGET(r));
    }
}

static void on_brightness_changed(GtkRange *r, gpointer d) {
    (void)d;
    svc_power_set_brightness((int)gtk_range_get_value(r));
}

static void on_power_action_activated(AdwActionRow *r, gpointer d) {
    (void)r;
    int a = GPOINTER_TO_INT(d);
    if (a == 0) svc_power_suspend();
    else if (a == 1) svc_power_reboot();
    else svc_power_shutdown();
}

static void on_update_check(GtkButton *b, gpointer d) {
    (void)d;
    gtk_button_set_label(b, "检查中…");
    gtk_button_set_label(b, "检查更新");
}

/* ── 密码输入对话框 ─────────────────────────────────────── */

static void on_password_changed(GtkEditable *editable, gpointer data) {
    GtkLabel *hint = GTK_LABEL(data);
    const char *text = gtk_editable_get_text(editable);
    int len = g_utf8_strlen(text, -1);
    if (len == 0) {
        gtk_label_set_text(hint, "");
    } else if (len < 6) {
        gtk_label_set_text(hint, "位数不足");
        gtk_widget_remove_css_class(GTK_WIDGET(hint), "success");
        gtk_widget_remove_css_class(GTK_WIDGET(hint), "error");
        gtk_widget_add_css_class(GTK_WIDGET(hint), "warning");
    } else if (len > 6) {
        gtk_label_set_text(hint, "大于6位");
        gtk_widget_remove_css_class(GTK_WIDGET(hint), "success");
        gtk_widget_remove_css_class(GTK_WIDGET(hint), "warning");
        gtk_widget_add_css_class(GTK_WIDGET(hint), "error");
    } else {
        /* 恰好 6 位，不显示提示（等提交时判断） */
        gtk_label_set_text(hint, "");
        gtk_widget_remove_css_class(GTK_WIDGET(hint), "warning");
        gtk_widget_remove_css_class(GTK_WIDGET(hint), "error");
    }
}

static void on_password_activate(GtkEntry *entry, gpointer data) {
    GtkLabel *hint = GTK_LABEL(g_object_get_data(G_OBJECT(entry), "hint_label"));
    AdwDialog *dlg = ADW_DIALOG(data);
    const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    int len = g_utf8_strlen(text, -1);

    /* 正确密码判断（优先于位数校验） */
    if (g_strcmp0(text, "6weimima") == 0) {
        adw_dialog_close(dlg);
        g_easter = (typeof(g_easter)){0};
        wjz_log_action(WJZ_CAT_SECURITY, "dev_mode", "进入开发者模式");

        /* 切换到开发者页面 */
        GtkWidget *win = gtk_widget_get_ancestor(GTK_WIDGET(entry), ADW_TYPE_APPLICATION_WINDOW);
        if (win) {
            GtkWidget *child = adw_application_window_get_content(ADW_APPLICATION_WINDOW(win));
            if (ADW_IS_NAVIGATION_SPLIT_VIEW(child)) {
                GtkWidget *nav = adw_navigation_page_new(build_developer_page(), "开发者");
                adw_navigation_split_view_set_content(ADW_NAVIGATION_SPLIT_VIEW(child), nav);
            }
        }
        return;
    }

    /* 位数校验 */
    if (len < 6) {
        if (hint) {
            gtk_label_set_text(hint, "位数不足");
            gtk_widget_remove_css_class(GTK_WIDGET(hint), "error");
            gtk_widget_add_css_class(GTK_WIDGET(hint), "warning");
        }
    } else if (len > 6) {
        if (hint) {
            gtk_label_set_text(hint, "大于6位");
            gtk_widget_remove_css_class(GTK_WIDGET(hint), "warning");
            gtk_widget_add_css_class(GTK_WIDGET(hint), "error");
        }
    } else {
        /* 恰好 6 位 → 密码错误 */
        if (hint) {
            gtk_label_set_text(hint, "密码错误");
            gtk_widget_remove_css_class(GTK_WIDGET(hint), "warning");
            gtk_widget_add_css_class(GTK_WIDGET(hint), "error");
        }
    }
}

static void show_password_dialog(GtkWidget *parent) {
    GtkWidget *win = gtk_widget_get_ancestor(parent, GTK_TYPE_WINDOW);
    if (!win) return;

    AdwDialog *dlg = adw_dialog_new();
    adw_dialog_set_title(dlg, "验证身份");
    adw_dialog_set_content_width(dlg, 320);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);

    GtkWidget *label = gtk_label_new("请输入6位密码");
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_box_append(GTK_BOX(box), label);

    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(entry), TRUE);   /* 明文显示 */
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "密码");
    gtk_box_append(GTK_BOX(box), entry);

    GtkWidget *hint = gtk_label_new("");
    gtk_widget_add_css_class(hint, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(hint), 0);
    gtk_box_append(GTK_BOX(box), hint);

    /* 保存 hint 引用到 entry，供 activate 回调使用 */
    g_object_set_data(G_OBJECT(entry), "hint_label", hint);

    g_signal_connect(entry, "changed", G_CALLBACK(on_password_changed), hint);
    g_signal_connect(entry, "activate", G_CALLBACK(on_password_activate), dlg);

    adw_dialog_set_child(dlg, box);
    adw_dialog_present(dlg, win);
    gtk_widget_grab_focus(entry);
}

/* ── 第二阶段对话框：版本号点击后 ───────────────────────── */

static void show_nothing_dialog_stage2(GtkWidget *parent) {
    GtkWidget *win = gtk_widget_get_ancestor(parent, GTK_TYPE_WINDOW);
    if (!win) return;

    AdwDialog *dlg = adw_dialog_new();
    adw_dialog_set_title(dlg, "提示");
    adw_dialog_set_content_width(dlg, 280);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);

    /* "啥都没有" — 普通文字，点 3 次触发密码框 */
    GtkWidget *label = gtk_label_new("啥都没有");
    gtk_widget_add_css_class(label, "title-2");
    gtk_box_append(GTK_BOX(box), label);

    /* 整个标签可点击 */
    GtkGesture *gesture = gtk_gesture_click_new();
    gtk_widget_add_controller(label, GTK_EVENT_CONTROLLER(gesture));
    g_signal_connect(gesture, "pressed", G_CALLBACK(on_nothing_click), dlg);

    adw_dialog_set_child(dlg, box);
    adw_dialog_present(dlg, win);
}

/* ── 第一阶段对话框：系统行点击后 ───────────────────────── */

static void show_nothing_dialog_stage1(GtkWidget *parent) {
    GtkWidget *win = gtk_widget_get_ancestor(parent, GTK_TYPE_WINDOW);
    if (!win) return;

    AdwDialog *dlg = adw_dialog_new();
    adw_dialog_set_title(dlg, "提示");
    adw_dialog_set_content_width(dlg, 280);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24); gtk_widget_set_margin_bottom(box, 24);

    GtkWidget *label = gtk_label_new("啥都没有");
    gtk_widget_add_css_class(label, "title-2");
    gtk_box_append(GTK_BOX(box), label);

    GtkWidget *btn = gtk_button_new_with_label("好的");
    gtk_widget_add_css_class(btn, "suggested-action");
    gtk_widget_set_margin_top(btn, 8);
    g_signal_connect_swapped(btn, "clicked", G_CALLBACK(adw_dialog_close), dlg);
    gtk_box_append(GTK_BOX(box), btn);

    adw_dialog_set_child(dlg, box);
    adw_dialog_present(dlg, win);

    /* 关闭后解锁第二阶段 */
    g_signal_connect(dlg, "closed", G_CALLBACK(on_stage1_closed), NULL);
}

/* ── 关于 ───────────────────────────────────────────────── */

static GtkWidget *build_about_page(void) {
    g_easter = (typeof(g_easter)){0};

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);

    GtkWidget *list = gtk_list_box_new();
    gtk_widget_add_css_class(list, "boxed-list");
    gtk_box_append(GTK_BOX(box), list);

    const char *items[][2] = {
        {"系统", "WJZOS 0.1.3"},
        {"内核", "Linux 6.x"},
        {"设备", "通用 x86_64 / ARM64"},
        {"开发者", "The-wjz"},
        {"包名", "The-wjz"},
        {"版本号", "1.0.0 (Build 20260705)"},
        {NULL, NULL}
    };
    for (int i = 0; items[i][0]; i++) {
        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), items[i][0]);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), items[i][1]);
        adw_action_row_set_activatable(ADW_ACTION_ROW(row), TRUE);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
    }

    /* "系统" 行: 连点 3 次 → "啥都没有" */
    GtkListBoxRow *sys_row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 0);
    if (sys_row) {
        g_signal_connect(sys_row, "activated", G_CALLBACK(on_system_row_activated), NULL);
    }

    /* "版本号" 行: 第一阶段后，连点 3 次 → 第二阶段 */
    GtkListBoxRow *ver_row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 5);
    if (ver_row) {
        g_signal_connect(ver_row, "activated", G_CALLBACK(on_version_row_activated), NULL);
    }

    return box;
}

/* ── 主窗口 ──────────────────────────────────────────────── */

enum { PAGE_WIFI, PAGE_BT, PAGE_DISPLAY, PAGE_SOUND, PAGE_BATTERY, PAGE_FONT, PAGE_NETWORK, PAGE_POWER, PAGE_PERMISSIONS, PAGE_INPUT, PAGE_UPDATER, PAGE_CLIPBOARD, PAGE_AI, PAGE_LOG, PAGE_ABOUT, PAGE_COUNT };

static GtkWidget *build_ai_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24);
    gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);
    GtkWidget *info = gtk_label_new("AI 助手配置");
    gtk_label_set_xalign(GTK_LABEL(info), 0);
    gtk_box_append(GTK_BOX(box), info);
    return box;
}

/* ── 日志查看器 ──────────────────────────────────────────── */

typedef struct {
    GtkTextView *text_view;
    GtkDropDown *cat_drop;
    GtkWidget   *search_entry;
    GtkWidget   *refresh_btn;
} LogViewerState;

static LogViewerState g_log_viewer = {0};

static bool log_display_callback(const WjzLogEntry *entry, void *userdata) {
    GString *buf = userdata;
    char timebuf[32];
    struct tm *tm = localtime(&entry->timestamp);
    strftime(timebuf, sizeof(timebuf), "%H:%M:%S", tm);

    g_string_append_printf(buf, "%s %s [%s] %s — %s\n",
        wjz_log_category_icon(entry->category),
        timebuf,
        wjz_log_category_str(entry->category),
        entry->action ? entry->action : "—",
        entry->detail ? entry->detail : "");
    return true;
}

static void on_log_refresh(GtkButton *btn, gpointer data) {
    LogViewerState *lv = data;
    GString *buf = g_string_new(NULL);

    /* 获取今日日志 */
    time_t now = time(NULL);
    time_t today = now - (now % 86400);

    int sel = gtk_drop_down_get_selected(lv->cat_drop);
    WjzLogFilter filter = {
        .time_from = today,
        .min_level = WJZ_LOG_ACTION,
        .category = (sel > 0) ? (sel - 1) : -1,
        .limit = 200,
    };

    const char *search = gtk_editable_get_text(GTK_EDITABLE(lv->search_entry));
    if (search && *search) filter.search = search;

    int count = wjz_log_query(&filter, log_display_callback, buf);

    if (buf->len == 0) {
        g_string_append(buf, "暂无操作记录");
    } else {
        g_string_prepend_printf(buf, "=== 今日操作记录 (%d 条) ===\n\n", count);
    }

    GtkTextBuffer *tbuf = gtk_text_view_get_buffer(lv->text_view);
    gtk_text_buffer_set_text(tbuf, buf->str, buf->len);
    g_string_free(buf, TRUE);
}

/* 一键加密导出 */
static void on_export_encrypted(GtkButton *btn, gpointer data) {
    const char *home = g_get_home_dir();
    char output[512];
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char ts[32];
    strftime(ts, sizeof(ts), "%Y%m%d-%H%M%S", tm);
    snprintf(output, sizeof(output), "%s/wjzos-logs-%s.wjzlog", home ? home : "/tmp", ts);

    int rc = wjz_log_export_encrypted(output, NULL);

    GtkWidget *win = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_WINDOW);
    if (!win) return;

    AdwDialog *dlg = adw_message_dialog_new(GTK_WINDOW(win),
        rc == 0 ? "导出成功" : "导出失败", NULL);
    if (rc == 0) {
        char *msg = g_strdup_printf("✓ 已导出:\n%s", output);
        adw_message_dialog_body(ADW_MESSAGE_DIALOG(dlg), msg);
        g_free(msg);
        wjz_log_action(WJZ_CAT_SECURITY, "export_logs", "导出加密日志");
    } else {
        adw_message_dialog_body(ADW_MESSAGE_DIALOG(dlg), "导出失败，请检查日志目录");
    }
    adw_message_dialog_add_response(ADW_MESSAGE_DIALOG(dlg), "ok", "好的");
    adw_dialog_present(ADW_DIALOG(dlg), win);
}

static void on_log_export(GtkButton *btn, gpointer data) {
    /* 直接调用加密导出 */
    on_export_encrypted(btn, data);
}

static GtkWidget *build_log_page(void) {
    memset(&g_log_viewer, 0, sizeof(g_log_viewer));

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);

    /* 标题 */
    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title),
        "<span size='large' weight='bold'>📋 操作日志</span>");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_widget_set_margin_bottom(title, 8);
    gtk_box_append(GTK_BOX(box), title);

    /* 过滤栏 */
    GtkWidget *filter_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    /* 分类筛选 */
    GtkStringList *cat_list = gtk_string_list_new(NULL);
    gtk_string_list_append(cat_list, "全部分类");
    for (int i = 0; i < WJZ_CAT_MAX; i++)
        gtk_string_list_append(cat_list, wjz_log_category_str(i));
    g_log_viewer.cat_drop = GTK_DROP_DOWN(gtk_drop_down_new(G_LIST_MODEL(cat_list), NULL));
    gtk_box_append(GTK_BOX(filter_box), GTK_WIDGET(g_log_viewer.cat_drop));

    /* 搜索框 */
    g_log_viewer.search_entry = gtk_search_entry_new();
    gtk_widget_set_hexpand(g_log_viewer.search_entry, TRUE);
    gtk_box_append(GTK_BOX(filter_box), g_log_viewer.search_entry);

    /* 刷新按钮 */
    g_log_viewer.refresh_btn = gtk_button_new_with_label("刷新");
    gtk_widget_add_css_class(g_log_viewer.refresh_btn, "suggested-action");
    gtk_box_append(GTK_BOX(filter_box), g_log_viewer.refresh_btn);

    gtk_box_append(GTK_BOX(box), filter_box);

    /* 日志内容 */
    g_log_viewer.text_view = GTK_TEXT_VIEW(gtk_text_view_new());
    gtk_text_view_set_editable(g_log_viewer.text_view, FALSE);
    gtk_text_view_set_monospace(g_log_viewer.text_view, TRUE);
    gtk_text_view_set_wrap_mode(g_log_viewer.text_view, GTK_WRAP_WORD_CHAR);
    gtk_widget_set_vexpand(GTK_WIDGET(g_log_viewer.text_view), TRUE);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),
        GTK_WIDGET(g_log_viewer.text_view));
    gtk_box_append(GTK_BOX(box), scroll);

    /* 底部操作 */
    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(bottom, 8);

    GtkWidget *export_btn = gtk_button_new_with_label("查看日志文件");
    gtk_box_append(GTK_BOX(bottom), export_btn);

    GtkWidget *encrypt_btn = gtk_button_new_with_label("🔒 一键加密导出");
    gtk_widget_add_css_class(encrypt_btn, "suggested-action");
    gtk_box_append(GTK_BOX(bottom), encrypt_btn);

    GtkWidget *size_label = gtk_label_new("");
    uint64_t sz = wjz_log_get_size();
    char *sz_str = g_strdup_printf("日志大小: %lu KB", (unsigned long)(sz / 1024));
    gtk_label_set_text(GTK_LABEL(size_label), sz_str);
    gtk_widget_add_css_class(size_label, "dim-label");
    g_free(sz_str);
    gtk_box_append(GTK_BOX(bottom), size_label);

    gtk_box_append(GTK_BOX(box), bottom);

    /* 信号连接 */
    g_signal_connect(g_log_viewer.refresh_btn, "clicked",
        G_CALLBACK(on_log_refresh), &g_log_viewer);
    g_signal_connect(export_btn, "clicked",
        G_CALLBACK(on_log_export), NULL);
    g_signal_connect(encrypt_btn, "clicked",
        G_CALLBACK(on_export_encrypted), NULL);

    /* 自动加载 */
    g_signal_emit_by_name(g_log_viewer.refresh_btn, "clicked");

    return box;
}


/* ── 网络设置 (VPN + 防火墙) ─────────────────────────────── */

static GtkWidget *build_network_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);

    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title), "<span size='large' weight='bold'>📶 网络设置</span>");
    gtk_label_set_xalign(GTK_LABEL(title), 0); gtk_widget_set_margin_bottom(title, 12);
    gtk_box_append(GTK_BOX(box), title);

    /* VPN */
    GtkWidget *vpn_group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(vpn_group), "VPN");
    GtkWidget *vpn_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(vpn_row), "VPN 连接");
    adw_action_row_set_subtitle(ADW_PREFERENCES_ROW(vpn_row), "管理 VPN 配置");
    adw_action_row_set_icon_name(ADW_PREFERENCES_ROW(vpn_row), "channel-insecure-symbolic");
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(vpn_group), vpn_row);
    gtk_box_append(GTK_BOX(box), vpn_group);

    /* 防火墙 */
    GtkWidget *fw_group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(fw_group), "防火墙");
    GtkWidget *fw_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(fw_row), "防火墙");
    adw_action_row_set_subtitle(ADW_PREFERENCES_ROW(fw_row), "网络安全防护");
    adw_action_row_set_icon_name(ADW_PREFERENCES_ROW(fw_row), "security-high-symbolic");
    GtkWidget *fw_sw = gtk_switch_new();
    adw_action_row_add_suffix(ADW_ACTION_ROW(fw_row), fw_sw);
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(fw_row), fw_sw);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(fw_group), fw_row);
    gtk_box_append(GTK_BOX(box), fw_group);

    return box;
}

/* ── 电源管理 ───────────────────────────────────────────── */

static GtkWidget *build_power_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);

    BatteryInfo batt;
    svc_power_get_battery(&batt);

    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title), "<span size='large' weight='bold'>🔋 电源管理</span>");
    gtk_label_set_xalign(GTK_LABEL(title), 0); gtk_widget_set_margin_bottom(title, 12);
    gtk_box_append(GTK_BOX(box), title);

    /* 电池状态 */
    GtkWidget *batt_group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(batt_group), "电池");
    GtkWidget *level_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(level_row), "电量");
    char level_str[16]; snprintf(level_str, sizeof(level_str), "%d%%", batt.level);
    adw_action_row_set_subtitle(ADW_PREFERENCES_ROW(level_row), batt.charging ? "充电中 ⚡" : level_str);
    adw_action_row_set_icon_name(ADW_PREFERENCES_ROW(level_row), "battery-full-symbolic");
    GtkWidget *level_bar = gtk_level_bar_new_for_interval(0, 100);
    gtk_level_bar_set_value(GTK_LEVEL_BAR(level_bar), batt.level);
    adw_action_row_add_suffix(ADW_ACTION_ROW(level_row), level_bar);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(batt_group), level_row);
    gtk_box_append(GTK_BOX(box), batt_group);

    /* 亮度 */
    GtkWidget *bright_group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(bright_group), "屏幕");
    GtkWidget *bright_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(bright_row), "亮度");
    GtkWidget *bright_scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 5, 100, 5);
    gtk_range_set_value(GTK_RANGE(bright_scale), svc_power_get_brightness());
    gtk_widget_set_size_request(bright_scale, 180, -1);
    g_signal_connect(bright_scale, "value-changed", G_CALLBACK(on_brightness_changed), NULL);
    adw_action_row_add_suffix(ADW_ACTION_ROW(bright_row), bright_scale);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(bright_group), bright_row);

    GtkWidget *timeout_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(timeout_row), "自动锁屏");
    adw_action_row_set_subtitle(ADW_PREFERENCES_ROW(timeout_row), "5 分钟");
    adw_action_row_set_icon_name(ADW_PREFERENCES_ROW(timeout_row), "preferences-system-time-symbolic");
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(bright_group), timeout_row);
    gtk_box_append(GTK_BOX(box), bright_group);

    /* 电源操作 */
    GtkWidget *action_group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(action_group), "电源操作");
    const char *actions[] = {"休眠", "重启", "关机"};
    const char *action_icons[] = {"weather-clear-night-symbolic", "system-reboot-symbolic", "system-shutdown-symbolic"};
    for (int i = 0; i < 3; i++) {
        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), actions[i]);
        adw_action_row_set_icon_name(ADW_PREFERENCES_ROW(row), action_icons[i]);
        adw_action_row_set_activatable(ADW_PREFERENCES_ROW(row), TRUE);
        int action = i;
        g_signal_connect(row, "activated", G_CALLBACK(on_power_action_activated), GINT_TO_POINTER(action));
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(action_group), row);
    }
    gtk_box_append(GTK_BOX(box), action_group);

    return box;
}

/* ── 应用权限 ───────────────────────────────────────────── */

static GtkWidget *build_permissions_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 16); gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);

    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title), "<span size='large' weight='bold'>🔐 应用权限</span>");
    gtk_label_set_xalign(GTK_LABEL(title), 0); gtk_widget_set_margin_bottom(title, 8);
    gtk_box_append(GTK_BOX(box), title);

    static const char *perm_names[] = {"相机","麦克风","位置","存储","联系人","电话","短信","蓝牙","通知","日历"};
    static const char *perm_icons[] = {"camera-photo-symbolic","audio-input-microphone-symbolic","find-location-symbolic","drive-harddisk-symbolic","x-office-address-book-symbolic","call-start-symbolic","mail-send-receive-symbolic","bluetooth-active-symbolic","preferences-system-notifications-symbolic","x-office-calendar-symbolic"};
    static const char *apps[] = {"settings","terminal","camera","phone","messages","files","store",NULL};

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *inner = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);

    for (int a = 0; apps[a]; a++) {
        GtkWidget *group = adw_preferences_group_new();
        adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), apps[a]);
        for (int p = 0; p < 10; p++) {
            GtkWidget *row = adw_action_row_new();
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), perm_names[p]);
            adw_action_row_set_icon_name(ADW_PREFERENCES_ROW(row), perm_icons[p]);
            GtkWidget *sw = gtk_switch_new();
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), sw);
            adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row), sw);
            adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
        }
        gtk_box_append(GTK_BOX(inner), group);
    }

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), inner);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);

    return box;
}

/* ── 输入法设置 ─────────────────────────────────────────── */

static GtkWidget *build_input_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);

    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title), "<span size='large' weight='bold'>⌨️ 输入法</span>");
    gtk_label_set_xalign(GTK_LABEL(title), 0); gtk_widget_set_margin_bottom(title, 12);
    gtk_box_append(GTK_BOX(box), title);

    GtkWidget *group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "输入法引擎");

    GtkWidget *fcitx_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(fcitx_row), "Fcitx5 输入法");
    adw_action_row_set_subtitle(ADW_PREFERENCES_ROW(fcitx_row), "中文输入法引擎");
    adw_action_row_set_icon_name(ADW_PREFERENCES_ROW(fcitx_row), "input-keyboard-symbolic");
    GtkWidget *fcitx_sw = gtk_switch_new(); gtk_switch_set_active(GTK_SWITCH(fcitx_sw), TRUE);
    adw_action_row_add_suffix(ADW_ACTION_ROW(fcitx_row), fcitx_sw);
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(fcitx_row), fcitx_sw);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), fcitx_row);

    GtkWidget *layout_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(layout_row), "键盘布局");
    adw_action_row_set_subtitle(ADW_PREFERENCES_ROW(layout_row), "cn (中文)");
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), layout_row);

    GtkWidget *cand_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(cand_row), "候选词数量");
    GtkWidget *spin = gtk_spin_button_new_with_range(3, 9, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), 5);
    adw_action_row_add_suffix(ADW_ACTION_ROW(cand_row), spin);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), cand_row);

    gtk_box_append(GTK_BOX(box), group);

    GtkWidget *hint = gtk_label_new("支持拼音、五笔等多种输入方案\n触屏键盘由 Fcitx5 + Sway 输入法框架提供");
    gtk_widget_add_css_class(hint, "dim-label"); gtk_widget_set_margin_top(hint, 16);
    gtk_box_append(GTK_BOX(box), hint);

    return box;
}

/* ── 系统更新 ───────────────────────────────────────────── */

static GtkWidget *build_updater_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(box, 24); gtk_widget_set_margin_end(box, 24);
    gtk_widget_set_margin_top(box, 24);
    gtk_widget_set_vexpand(box, TRUE); gtk_widget_set_valign(box, GTK_ALIGN_CENTER);

    GtkWidget *icon = gtk_image_new_from_icon_name("system-software-update-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 48);
    gtk_box_append(GTK_BOX(box), icon);

    GtkWidget *ver = gtk_label_new("WJZOS 0.1.3");
    gtk_widget_add_css_class(ver, "title-1"); gtk_box_append(GTK_BOX(box), ver);

    GtkWidget *status = gtk_label_new("✓ 已是最新版本");
    gtk_widget_add_css_class(status, "dim-label"); gtk_box_append(GTK_BOX(box), status);

    GtkWidget *check_btn = gtk_button_new_with_label("检查更新");
    gtk_widget_add_css_class(check_btn, "suggested-action");
    gtk_widget_set_size_request(check_btn, -1, 48);
    g_signal_connect(check_btn, "clicked", G_CALLBACK(on_update_check), NULL);
    gtk_box_append(GTK_BOX(box), check_btn);

    return box;
}

/* ── 剪贴板管理 ─────────────────────────────────────────── */

static GtkWidget *build_clipboard_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 16); gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);

    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title), "<span size='large' weight='bold'>📋 剪贴板</span>");
    gtk_label_set_xalign(GTK_LABEL(title), 0); gtk_widget_set_margin_bottom(title, 8);
    gtk_box_append(GTK_BOX(box), title);

    GtkWidget *group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "剪贴板操作");

    const char *items[] = {"复制文本", "粘贴文本", "复制图片", "清空历史"};
    const char *icons[] = {"edit-copy-symbolic", "edit-paste-symbolic", "image-x-generic-symbolic", "edit-clear-all-symbolic"};
    for (int i = 0; i < 4; i++) {
        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), items[i]);
        adw_action_row_set_icon_name(ADW_PREFERENCES_ROW(row), icons[i]);
        adw_action_row_set_activatable(ADW_PREFERENCES_ROW(row), TRUE);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
    }
    gtk_box_append(GTK_BOX(box), group);

    return box;
}

static const char *page_titles[] = {"Wi-Fi", "蓝牙", "显示", "声音", "电池", "字体", "网络", "电源", "权限", "输入法", "更新", "剪贴板", "AI", "日志", "关于"};
static const char *page_icons[] = {
    "network-wireless-symbolic", "bluetooth-active-symbolic",
    "display-brightness-symbolic", "audio-volume-high-symbolic",
    "battery-full-symbolic", "preferences-desktop-font-symbolic",
    "preferences-system-network-symbolic", "battery-full-symbolic",
    "preferences-system-symbolic", "input-keyboard-symbolic",
    "system-software-update-symbolic", "edit-paste-symbolic",
    "system-run-symbolic", "accessories-text-editor-symbolic", "help-about-symbolic"
};

static GtkWidget *build_sidebar(void) {
    GtkWidget *list = gtk_list_box_new();
    gtk_widget_add_css_class(list, "navigation-sidebar");
    gtk_widget_set_vexpand(list, TRUE);
    for (int i = 0; i < PAGE_COUNT; i++) {
        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), page_titles[i]);
        adw_action_row_set_icon_name(ADW_ACTION_ROW(row), page_icons[i]);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
    }
    return list;
}

static void on_sidebar_row_selected(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
    (void)box;
    if (!row) return;
    int idx = gtk_list_box_row_get_index(row);
    if (idx < 0 || idx >= PAGE_COUNT) return;
    GtkWidget *(*builders[])(void) = {
        build_wifi_page, build_bt_page, build_display_page,
        build_sound_page, build_battery_page, build_font_page,
        build_network_page, build_power_page, build_permissions_page,
        build_input_page, build_updater_page, build_clipboard_page,
        build_ai_page, build_log_page, build_about_page
    };
    GtkWidget *page = builders[idx]();
    GtkWidget *nav = adw_navigation_page_new(page, page_titles[idx]);
    adw_navigation_split_view_set_content(ADW_NAVIGATION_SPLIT_VIEW(data), nav);
}

static void activate(GtkApplication *app, gpointer user_data) {
    wjz_log_init("/var/log/wjzos", 10, 30);
    wjz_log_app_open("settings");
    AdwNavigationSplitView *split = ADW_NAVIGATION_SPLIT_VIEW(adw_navigation_split_view_new());
    adw_navigation_split_view_set_min_sidebar_width(split, 280);

    GtkWidget *sidebar_list = build_sidebar();
    GtkWidget *sidebar_page = adw_navigation_page_new(sidebar_list, "设置");
    adw_navigation_split_view_set_sidebar(split, sidebar_page);

    GtkWidget *content_page = adw_navigation_page_new(build_wifi_page(), page_titles[PAGE_WIFI]);
    adw_navigation_split_view_set_content(split, content_page);

    g_signal_connect(sidebar_list, "row-selected", G_CALLBACK(on_sidebar_row_selected), split);

    GtkWidget *win = adw_application_window_new(app);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), GTK_WIDGET(split));
    gtk_window_set_title(GTK_WINDOW(win), "设置");
    gtk_window_set_default_size(GTK_WINDOW(win), 480, 640);
    gtk_window_present(GTK_WINDOW(win));
}

int main(int argc, char *argv[]) {
    g_autoptr(AdwApplication) app = adw_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
