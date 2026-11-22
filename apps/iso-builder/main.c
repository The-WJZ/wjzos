/*
 * iso-builder.c — WJZOS 定制 ISO 构建器 (GTK4 + libadwaita)
 *
 * 功能:
 *   - 选择一个或多个应用
 *   - 预览 ISO 内容
 *   - Kiosk 模式配置
 *   - 一键构建 ISO
 *   - 实时构建日志
 */

#include <gtk/gtk.h>
#include <adwaita.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../adw-compat.h"
#include "../../shell/gtk-compat.h"

/* ============================================================
 *  应用数据
 * ============================================================ */

typedef struct {
    const char *id;          /* 应用 ID */
    const char *name;        /* 显示名称 */
    const char *desc;        /* 描述 */
    const char *icon;        /* 图标 emoji */
    const char *deps;        /* 依赖 (逗号分隔) */
    bool       selected;     /* 是否选中 */
    bool       is_kiosk;     /* 是否适合 Kiosk 模式 */
    GtkWidget *check;        /* CheckBox 控件 */
} AppEntry;

static AppEntry all_apps[] = {
    {"browser",      "浏览器",     "网页浏览",     "🌐", "network",   false, true,  NULL},
    {"weather",      "天气",       "天气预报",     "🌤️", "network",   false, true,  NULL},
    {"calc",         "计算器",     "基础计算",     "🧮", "",          false, true,  NULL},
    {"calculator",   "科学计算器", "高级计算",     "🧮", "",          false, false, NULL},
    {"clock",        "时钟",       "世界时钟",     "🕐", "",          false, true,  NULL},
    {"alarm",        "闹钟",       "定时提醒",     "🔔", "",          false, false, NULL},
    {"calendar",     "日历",       "日程管理",     "📅", "",          false, false, NULL},
    {"files",        "文件管理",   "文件浏览",     "📁", "",          false, false, NULL},
    {"code-editor",  "代码编辑器", "文本编辑",     "💻", "",          false, false, NULL},
    {"terminal",     "终端",       "命令行",       "⬛", "",          false, false, NULL},
    {"settings",     "设置",       "系统设置",     "⚙️", "",          false, false, NULL},
    {"gallery",      "相册",       "图片浏览",     "🖼️", "",          false, true,  NULL},
    {"camera",       "相机",       "拍照录像",     "📷", "",          false, false, NULL},
    {"screenshot",   "截图",       "屏幕截图",     "📸", "",          false, false, NULL},
    {"recorder",     "录音机",     "音频录制",     "🎙️", "",          false, false, NULL},
    {"scanner",      "扫描仪",     "二维码扫描",   "📷", "",          false, true,  NULL},
    {"contacts",     "通讯录",     "联系人管理",   "👤", "",          false, false, NULL},
    {"messages",     "消息",       "即时通讯",     "💬", "network",   false, false, NULL},
    {"phone",        "电话",       "拨号通话",     "📞", "",          false, false, NULL},
    {"network",      "网络设置",   "WiFi/蓝牙",    "📶", "settings",  false, false, NULL},
    {"store",        "应用商店",   "应用下载",     "🏪", "network",   false, false, NULL},
    {"file-archiver","压缩工具",   "解压缩文件",   "📦", "",          false, false, NULL},
    {"time-machine", "时光机",     "系统备份",     "⏰", "",          false, false, NULL},
    {"winblocker",   "窗口拦截器", "弹窗拦截",     "🛡️", "",          false, false, NULL},
};
static int num_apps = sizeof(all_apps) / sizeof(all_apps[0]);

/* ============================================================
 *  全局状态
 * ============================================================ */

typedef struct {
    AdwApplicationWindow *win;
    GtkListBox           *app_list;
    GtkLabel             *selected_label;
    GtkLabel             *size_label;
    GtkEntry             *name_entry;
    GtkSwitch            *kiosk_switch;
    GtkDropDown          *kiosk_app_dropdown;
    GtkSwitch            *shell_switch;
    GtkSwitch            *settings_switch;
    GtkButton            *build_btn;
    GtkTextView          *log_view;
    GtkRevealer          *log_revealer;
    GtkProgressBar       *progress;
    GtkStack             *stack;
    GtkBox               *preview_box;
    GtkLabel             *preview_label;
    GtkButton            *back_btn;
    GtkButton            *confirm_btn;
} AppWidgets;

static AppWidgets g_widgets;

/* ============================================================
 *  辅助函数
 * ============================================================ */

/** 获取选中的应用数量 */
static int get_selected_count(void) {
    int count = 0;
    for (int i = 0; i < num_apps; i++) {
        if (all_apps[i].selected) count++;
    }
    return count;
}

/** 获取选中应用的逗号分隔列表 */
static char *get_selected_apps_str(void) {
    char *buf = malloc(1024);
    buf[0] = '\0';
    bool first = true;
    for (int i = 0; i < num_apps; i++) {
        if (all_apps[i].selected) {
            if (!first) strncat(buf, ",", sizeof(buf)-strlen(buf)-1);
            strncat(buf, all_apps[i].id, sizeof(buf)-strlen(buf)-1);
            first = false;
        }
    }
    return buf;
}

/** 估算 ISO 大小 (MB) */
static int estimate_iso_size(void) {
    int base_size = 80;   /* 基础系统 ~80MB */
    int app_size = 5;     /* 每个应用 ~5MB */
    int count = get_selected_count();
    if (gtk_switch_get_active(g_widgets.shell_switch)) count++;
    if (gtk_switch_get_active(g_widgets.settings_switch)) count++;
    return base_size + count * app_size;
}

/** 更新统计标签 */
static void update_stats(void) {
    int count = get_selected_count();
    char label[128];
    snprintf(label, sizeof(label), "已选择 <b>%d</b> 个应用", count);
    gtk_label_set_markup(g_widgets.selected_label, label);

    int size = estimate_iso_size();
    char size_str[64];
    snprintf(size_str, sizeof(size_str), "预估大小: ~%d MB", size);
    gtk_label_set_text(g_widgets.size_label, size_str);

    gtk_widget_set_sensitive(GTK_WIDGET(g_widgets.build_btn), count > 0);
}

/** 日志输出 */
static void append_log(const char *text) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(g_widgets.log_view);
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buf, &end);
    gtk_text_buffer_insert(buf, &end, text, -1);
    /* 滚动到底部 */
    gtk_text_view_scroll_to_iter(g_widgets.log_view, &end, 0.0, FALSE, 0, 0);
}

/** 检查依赖 */
static bool has_all_deps(int idx) {
    if (!all_apps[idx].deps || all_apps[idx].deps[0] == '\0') return true;

    char deps_copy[256];
    strncpy(deps_copy, all_apps[idx].deps, sizeof(deps_copy) - 1);
    deps_copy[sizeof(deps_copy) - 1] = '\0';

    char *token = strtok(deps_copy, ",");
    while (token) {
        while (*token == ' ') token++;
        bool found = false;
        for (int i = 0; i < num_apps; i++) {
            if (strcmp(all_apps[i].id, token) == 0 && all_apps[i].selected) {
                found = true;
                break;
            }
        }
        if (!found) return false;
        token = strtok(NULL, ",");
    }
    return true;
}

/* ============================================================
 *  UI 回调
 * ============================================================ */

/** 应用选中状态变更 */
static void on_app_toggled(GtkCheckButton *check, gpointer user_data) {
    int idx = GPOINTER_TO_INT(user_data);
    all_apps[idx].selected = gtk_check_button_get_active(check);
    update_stats();
}

/** 全选 */
static void on_select_all(GtkButton *btn, gpointer data) {
    (void)btn; (void)data;
    for (int i = 0; i < num_apps; i++) {
        all_apps[i].selected = true;
        if (all_apps[i].check)
            gtk_check_button_set_active(GTK_CHECK_BUTTON(all_apps[i].check), true);
    }
    update_stats();
}

/** 全不选 */
static void on_deselect_all(GtkButton *btn, gpointer data) {
    (void)btn; (void)data;
    for (int i = 0; i < num_apps; i++) {
        all_apps[i].selected = false;
        if (all_apps[i].check)
            gtk_check_button_set_active(GTK_CHECK_BUTTON(all_apps[i].check), false);
    }
    update_stats();
}

/** 选择 Kiosk 推荐 */
static void on_select_kiosk(GtkButton *btn, gpointer data) {
    (void)btn; (void)data;
    for (int i = 0; i < num_apps; i++) {
        all_apps[i].selected = all_apps[i].is_kiosk;
        if (all_apps[i].check)
            gtk_check_button_set_active(GTK_CHECK_BUTTON(all_apps[i].check), all_apps[i].is_kiosk);
    }
    gtk_switch_set_active(g_widgets.kiosk_switch, true);
    update_stats();
}

/** Kiosk 模式切换 */
static void on_kiosk_switch(GtkSwitch *sw, gboolean state, gpointer data) {
    (void)sw; (void)data;
    gtk_widget_set_sensitive(GTK_WIDGET(g_widgets.kiosk_app_dropdown), state);
    if (state) {
        /* 自动选择第一个选中的应用作为 Kiosk 应用 */
        for (int i = 0; i < num_apps; i++) {
            if (all_apps[i].selected) {
                gtk_drop_down_set_selected(g_widgets.kiosk_app_dropdown, i);
                break;
            }
        }
    }
}

/** 生成预览内容 */
static char *generate_preview(void) {
    char *buf = malloc(4096);
    int pos = 0;

    const char *name = gtk_editable_get_text(GTK_EDITABLE(g_widgets.name_entry));
    bool kiosk = gtk_switch_get_active(g_widgets.kiosk_switch);
    bool shell = gtk_switch_get_active(g_widgets.shell_switch);
    bool settings = gtk_switch_get_active(g_widgets.settings_switch);

    pos += snprintf(buf + pos, 4096 - pos,
        "╔══════════════════════════════════════╗\n"
        "║    定制 ISO 预览                      ║\n"
        "╚══════════════════════════════════════╝\n\n"
        "  名称: %s\n"
        "  模式: %s\n"
        "  Shell: %s\n"
        "  设置: %s\n"
        "  预估大小: ~%d MB\n\n"
        "  ── 包含应用 (%d个) ──\n",
        name[0] ? name : "WJZOS-Custom",
        kiosk ? "Kiosk (单应用全屏)" : "标准桌面",
        shell ? "包含" : "不包含",
        settings ? "包含" : "不包含",
        estimate_iso_size(),
        get_selected_count());

    for (int i = 0; i < num_apps; i++) {
        if (all_apps[i].selected) {
            pos += snprintf(buf + pos, 4096 - pos, "    %s  %s — %s\n",
                           all_apps[i].icon, all_apps[i].name, all_apps[i].desc);
            if (!has_all_deps(i)) {
                pos += snprintf(buf + pos, 4096 - pos,
                    "      ⚠️  缺少依赖: %s\n", all_apps[i].deps);
            }
        }
    }

    pos += snprintf(buf + pos, 4096 - pos,
        "\n  ── 适用场景 ──\n"
        "    • 火车站/机场信息终端\n"
        "    • 公共查询机\n"
        "    • 工业控制终端\n"
        "    • 教育机房\n"
        "    • 数字标牌\n");

    return buf;
}

/** 进入预览 */
static void on_preview(GtkButton *btn, gpointer data) {
    (void)btn; (void)data;
    if (get_selected_count() == 0) {
        GtkWidget *dialog = adw_message_dialog_new(g_widgets.win,
            "未选择应用", "请至少选择一个应用");
        adw_message_dialog_add_response(ADW_MESSAGE_DIALOG(dialog), "ok", "确定");
        adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(g_widgets.win));
        return;
    }

    char *preview = generate_preview();
    gtk_label_set_text(g_widgets.preview_label, preview);
    free(preview);

    gtk_stack_set_visible_child_name(g_widgets.stack, "preview");
}

/** 返回选择 */
static void on_back(GtkButton *btn, gpointer data) {
    (void)btn; (void)data;
    gtk_stack_set_visible_child_name(g_widgets.stack, "select");
}

/** 构建完成回调 */
static void on_build_complete(GObject *source, GAsyncResult *res, gpointer data) {
    (void)source; (void)res;
    GSubprocess *proc = data;
    GError *err = NULL;
    if (!g_subprocess_wait_finish(proc, res, &err)) {
        append_log("构建失败\n");
        g_error_free(err);
    } else {
        int status = g_subprocess_get_exit_status(proc);
        if (status == 0) {
            append_log("\n✓ ISO 构建成功!\n");
            gtk_progress_bar_set_fraction(g_widgets.progress, 1.0);
        } else {
            append_log("\n✗ 构建失败\n");
        }
    }
    gtk_widget_set_sensitive(GTK_WIDGET(g_widgets.build_btn), TRUE);
    g_object_unref(proc);
}

/** 开始构建 */
static void on_build(GtkButton *btn, gpointer data) {
    (void)btn; (void)data;

    const char *name = gtk_editable_get_text(GTK_EDITABLE(g_widgets.name_entry));
    bool kiosk = gtk_switch_get_active(g_widgets.kiosk_switch);
    bool shell = gtk_switch_get_active(g_widgets.shell_switch);
    bool settings = gtk_switch_get_active(g_widgets.settings_switch);

    char *apps_str = get_selected_apps_str();

    /* 显示日志区域 */
    gtk_revealer_set_reveal_child(g_widgets.log_revealer, TRUE);
    gtk_progress_bar_set_fraction(g_widgets.progress, 0.0);
    gtk_widget_set_sensitive(GTK_WIDGET(g_widgets.build_btn), FALSE);

    append_log("开始构建定制 ISO...\n");
    append_log("  应用: ");
    append_log(apps_str);
    append_log("\n");

    /* 构建命令 */
    char cmd[2048];
    int len = snprintf(cmd, sizeof(cmd),
        "pkexec %s/tools/build-custom-iso.sh"
        " --apps \"%s\""
        " --name \"%s\"",
        getenv("HOME") ? getenv("HOME") : "/usr/share/wjzos",
        apps_str,
        name[0] ? name : "WJZOS-Custom");

    if (kiosk) len += snprintf(cmd + len, sizeof(cmd) - len, " --mode kiosk");
    if (!shell) len += snprintf(cmd + len, sizeof(cmd) - len, " --no-shell");
    if (!settings) len += snprintf(cmd + len, sizeof(cmd) - len, " --no-settings");

    /* Kiosk 自动启动应用 */
    if (kiosk) {
        guint sel = gtk_drop_down_get_selected(g_widgets.kiosk_app_dropdown);
        if (sel < num_apps) {
            len += snprintf(cmd + len, sizeof(cmd) - len,
                " --autostart %s", all_apps[sel].id);
        }
    }

    free(apps_str);

    append_log("执行: ");
    append_log(cmd);
    append_log("\n\n");

    /* 异步执行 */
    GError *err = NULL;
    GSubprocess *proc = g_subprocess_new(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE,
        &err, "/bin/sh", "-c", cmd, NULL);

    if (!proc) {
        append_log("启动构建失败: ");
        append_log(err->message);
        g_error_free(err);
        gtk_widget_set_sensitive(GTK_WIDGET(g_widgets.build_btn), TRUE);
        return;
    }

    g_subprocess_wait_async(proc, NULL, on_build_complete, proc);
    gtk_progress_bar_pulse(g_widgets.progress);

    /* 简单的进度动画 */
    g_timeout_add(500, (GSourceFunc)gtk_progress_bar_pulse, g_widgets.progress);
}

/* ============================================================
 *  UI 构建
 * ============================================================ */

static GtkWidget *build_app_row(int idx) {
    AppEntry *app = &all_apps[idx];

    GtkWidget *row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), app->name);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), app->desc);
    adw_action_row_set_activatable(ADW_ACTION_ROW(row), TRUE);

    /* 图标 */
    GtkWidget *icon = gtk_label_new(app->icon);
    gtk_widget_set_size_request(icon, 32, 32);
    adw_action_row_add_prefix(ADW_ACTION_ROW(row), icon);

    /* Checkbox */
    GtkWidget *check = gtk_check_button_new();
    gtk_widget_set_valign(check, GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(ADW_ACTION_ROW(row), check);

    g_signal_connect(check, "toggled", G_CALLBACK(on_app_toggled), GINT_TO_POINTER(idx));
    app->check = check;

    return row;
}

static GtkWidget *build_select_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    /* 标题 */
    GtkWidget *header = gtk_label_new("定制 ISO 构建器");
    gtk_widget_add_css_class(header, "title-1");
    gtk_widget_set_margin_top(header, 20);
    gtk_widget_set_margin_start(header, 16);
    gtk_label_set_xalign(GTK_LABEL(header), 0);
    gtk_box_append(GTK_BOX(box), header);

    GtkWidget *subtitle = gtk_label_new("选择要包含的应用，构建定制系统镜像");
    gtk_widget_add_css_class(subtitle, "dim-label");
    gtk_widget_set_margin_start(subtitle, 16);
    gtk_widget_set_margin_bottom(subtitle, 12);
    gtk_label_set_xalign(GTK_LABEL(subtitle), 0);
    gtk_box_append(GTK_BOX(box), subtitle);

    /* 名称输入 */
    GtkWidget *name_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(name_row), "ISO 名称");
    g_widgets.name_entry = GTK_ENTRY(gtk_entry_new());
    gtk_editable_set_text(GTK_EDITABLE(g_widgets.name_entry), "WJZOS-Custom");
    gtk_entry_set_placeholder_text(g_widgets.name_entry, "输入名称");
    gtk_widget_set_valign(GTK_WIDGET(g_widgets.name_entry), GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(ADW_ACTION_ROW(name_row), GTK_WIDGET(g_widgets.name_entry));
    gtk_box_append(GTK_BOX(box), name_row);

    /* Kiosk 模式 */
    GtkWidget *kiosk_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(kiosk_row), "Kiosk 模式");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(kiosk_row), "单应用全屏，禁止退出");
    g_widgets.kiosk_switch = GTK_SWITCH(gtk_switch_new());
    gtk_widget_set_valign(GTK_WIDGET(g_widgets.kiosk_switch), GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(ADW_ACTION_ROW(kiosk_row), GTK_WIDGET(g_widgets.kiosk_switch));
    g_signal_connect(g_widgets.kiosk_switch, "state-set", G_CALLBACK(on_kiosk_switch), NULL);
    gtk_box_append(GTK_BOX(box), kiosk_row);

    /* Kiosk 启动应用 */
    GtkWidget *kiosk_app_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(kiosk_app_row), "Kiosk 启动应用");
    /* 创建下拉列表 */
    GListStore *store = g_list_store_new(G_TYPE_STRING);
    for (int i = 0; i < num_apps; i++) {
        GValue val = G_VALUE_INIT;
        g_value_init(&val, G_TYPE_STRING);
        g_value_set_string(&val, all_apps[i].name);
        g_list_store_append(store, &val);
        g_value_unset(&val);
    }
    GtkExpression *expr = gtk_constant_expression_new(G_TYPE_STRING, "WJZOS");
    g_widgets.kiosk_app_dropdown = GTK_DROP_DOWN(gtk_drop_down_new(G_LIST_STORE(store), expr));
    gtk_widget_set_sensitive(GTK_WIDGET(g_widgets.kiosk_app_dropdown), FALSE);
    adw_action_row_add_suffix(ADW_ACTION_ROW(kiosk_app_row), GTK_WIDGET(g_widgets.kiosk_app_dropdown));
    gtk_box_append(GTK_BOX(box), kiosk_app_row);

    /* 包含 Shell / 设置 */
    GtkWidget *shell_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(shell_row), "包含桌面 Shell");
    g_widgets.shell_switch = GTK_SWITCH(gtk_switch_new());
    gtk_switch_set_active(g_widgets.shell_switch, TRUE);
    gtk_widget_set_valign(GTK_WIDGET(g_widgets.shell_switch), GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(ADW_ACTION_ROW(shell_row), GTK_WIDGET(g_widgets.shell_switch));
    gtk_box_append(GTK_BOX(box), shell_row);

    GtkWidget *settings_row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(settings_row), "包含设置应用");
    g_widgets.settings_switch = GTK_SWITCH(gtk_switch_new());
    gtk_switch_set_active(g_widgets.settings_switch, TRUE);
    gtk_widget_set_valign(GTK_WIDGET(g_widgets.settings_switch), GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(ADW_ACTION_ROW(settings_row), GTK_WIDGET(g_widgets.settings_switch));
    gtk_box_append(GTK_BOX(box), settings_row);

    /* 快捷按钮 */
    GtkWidget *btn_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(btn_box, 16);
    gtk_widget_set_margin_end(btn_box, 16);
    gtk_widget_set_margin_top(btn_box, 8);
    gtk_widget_set_margin_bottom(btn_box, 8);

    GtkWidget *btn_all = gtk_button_new_with_label("全选");
    g_signal_connect(btn_all, "clicked", G_CALLBACK(on_select_all), NULL);
    gtk_box_append(GTK_BOX(btn_box), btn_all);

    GtkWidget *btn_none = gtk_button_new_with_label("全不选");
    g_signal_connect(btn_none, "clicked", G_CALLBACK(on_deselect_all), NULL);
    gtk_box_append(GTK_BOX(btn_box), btn_none);

    GtkWidget *btn_kiosk = gtk_button_new_with_label("Kiosk 推荐");
    gtk_widget_add_css_class(btn_kiosk, "suggested-action");
    g_signal_connect(btn_kiosk, "clicked", G_CALLBACK(on_select_kiosk), NULL);
    gtk_box_append(GTK_BOX(btn_box), btn_kiosk);

    gtk_box_append(GTK_BOX(box), btn_box);

    /* 应用列表 */
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    g_widgets.app_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_add_css_class(GTK_WIDGET(g_widgets.app_list), "boxed-list");
    gtk_widget_set_margin_start(GTK_WIDGET(g_widgets.app_list), 16);
    gtk_widget_set_margin_end(GTK_WIDGET(g_widgets.app_list), 16);

    for (int i = 0; i < num_apps; i++) {
        gtk_list_box_append(g_widgets.app_list, build_app_row(i));
    }
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(g_widgets.app_list));
    gtk_box_append(GTK_BOX(box), scroll);

    /* 底部统计和按钮 */
    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_start(bottom, 16);
    gtk_widget_set_margin_end(bottom, 16);
    gtk_widget_set_margin_top(bottom, 12);
    gtk_widget_set_margin_bottom(bottom, 16);

    g_widgets.selected_label = GTK_LABEL(gtk_label_new(NULL));
    gtk_label_set_markup(g_widgets.selected_label, "已选择 <b>0</b> 个应用");
    gtk_box_append(GTK_BOX(bottom), GTK_WIDGET(g_widgets.selected_label));

    g_widgets.size_label = GTK_LABEL(gtk_label_new("预估大小: ~80 MB"));
    gtk_widget_add_css_class(GTK_WIDGET(g_widgets.size_label), "dim-label");
    gtk_box_append(GTK_BOX(bottom), GTK_WIDGET(g_widgets.size_label));

    GtkWidget *spacer = gtk_label_new(NULL);
    gtk_widget_set_hexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(bottom), spacer);

    g_widgets.build_btn = GTK_BUTTON(gtk_button_new_with_label("  下一步: 预览"));
    gtk_widget_add_css_class(GTK_WIDGET(g_widgets.build_btn), "suggested-action");
    gtk_widget_set_sensitive(GTK_WIDGET(g_widgets.build_btn), FALSE);
    g_signal_connect(g_widgets.build_btn, "clicked", G_CALLBACK(on_preview), NULL);
    gtk_box_append(GTK_BOX(bottom), GTK_WIDGET(g_widgets.build_btn));

    gtk_box_append(GTK_BOX(box), bottom);

    return box;
}

static GtkWidget *build_preview_page(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);

    /* 顶部按钮 */
    GtkWidget *top_btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    g_widgets.back_btn = GTK_BUTTON(gtk_button_new_with_label("← 返回修改"));
    g_signal_connect(g_widgets.back_btn, "clicked", G_CALLBACK(on_back), NULL);
    gtk_box_append(GTK_BOX(top_btns), GTK_WIDGET(g_widgets.back_btn));

    GtkWidget *spacer = gtk_label_new(NULL);
    gtk_widget_set_hexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(top_btns), spacer);

    g_widgets.confirm_btn = GTK_BUTTON(gtk_button_new_with_label("  开始构建"));
    gtk_widget_add_css_class(GTK_WIDGET(g_widgets.confirm_btn), "suggested-action");
    g_signal_connect(g_widgets.confirm_btn, "clicked", G_CALLBACK(on_build), NULL);
    gtk_box_append(GTK_BOX(top_btns), GTK_WIDGET(g_widgets.confirm_btn));
    gtk_box_append(GTK_BOX(box), top_btns);

    /* 预览内容 */
    g_widgets.preview_label = GTK_LABEL(gtk_label_new(NULL));
    gtk_widget_add_css_class(GTK_WIDGET(g_widgets.preview_label), "monospace");
    gtk_label_set_xalign(g_widgets.preview_label, 0);
    gtk_label_set_yalign(g_widgets.preview_label, 0);
    gtk_widget_set_vexpand(GTK_WIDGET(g_widgets.preview_label), TRUE);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(g_widgets.preview_label));
    gtk_box_append(GTK_BOX(box), scroll);

    /* 进度条 */
    g_widgets.progress = GTK_PROGRESS_BAR(gtk_progress_bar_new());
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(g_widgets.progress));

    /* 日志 */
    g_widgets.log_revealer = GTK_REVEALER(gtk_revealer_new());
    g_widgets.log_view = GTK_TEXT_VIEW(gtk_text_view_new());
    gtk_text_view_set_editable(g_widgets.log_view, FALSE);
    gtk_text_view_set_monospace(g_widgets.log_view, TRUE);
    gtk_widget_set_size_request(GTK_WIDGET(g_widgets.log_view), -1, 150);

    GtkWidget *log_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(log_scroll), GTK_WIDGET(g_widgets.log_view));
    gtk_revealer_set_child(g_widgets.log_revealer, log_scroll);
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(g_widgets.log_revealer));

    return box;
}

/* ============================================================
 *  主函数
 * ============================================================ */

static void on_activate(AdwApplication *app, gpointer data) {
    (void)data;

    /* CSS */
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        ".title-1 { font-size: 24px; font-weight: 700; }"
        ".dim-label { opacity: 0.6; }"
        ".monospace { font-family: monospace; font-size: 12px; }"
    );
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    /* 窗口 */
    g_widgets.win = ADW_APPLICATION_WINDOW(adw_application_window_new(app));
    gtk_window_set_title(GTK_WINDOW(g_widgets.win), "WJZOS 定制 ISO 构建器");
    gtk_window_set_default_size(GTK_WINDOW(g_widgets.win), 480, 720);

    /* Stack: 选择页 + 预览页 */
    g_widgets.stack = GTK_STACK(gtk_stack_new());
    gtk_stack_set_transition_type(g_widgets.stack, GTK_STACK_TRANSITION_TYPE_SLIDE_LEFT_RIGHT);

    gtk_stack_add_named(g_widgets.stack, build_select_page(), "select");
    gtk_stack_add_named(g_widgets.stack, build_preview_page(), "preview");

    gtk_stack_set_visible_child_name(g_widgets.stack, "select");

    gtk_window_set_child(GTK_WINDOW(g_widgets.win), GTK_WIDGET(g_widgets.stack));
    gtk_window_present(GTK_WINDOW(g_widgets.win));
}

int main(int argc, char *argv[]) {
    AdwApplication *app = adw_application_new("wjzos.iso-builder", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    int ret = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return ret;
}
