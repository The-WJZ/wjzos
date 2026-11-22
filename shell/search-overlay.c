/*
 * WJZOS — search-overlay.c
 *
 * 全局搜索覆盖层实现
 *
 * 功能：
 *   1. 桌面下滑调出搜索框
 *   2. 实时搜索本地 App 和系统设置（优先显示）
 *   3. 搜索引擎 / AI 模式可切换
 *   4. AI 模式：调用远程 API，支持手机操作能力
 *   5. AI 执行操作时在灵动岛（Capsule）显示进度
 */

#include "search-overlay.h"
#include "ai-backend.h"
#include "gtk-compat.h"
#include <string.h>
#include <json-glib/json-glib.h>

#define SEARCH_CONFIG_PATH "/opt/wjzos/config/ai.json"

/* ── 读取默认搜索模式 ── */
static gboolean read_default_ai_mode(void) {
    gchar *data = NULL; gsize len = 0;
    if (!g_file_get_contents(SEARCH_CONFIG_PATH, &data, &len, NULL)) return FALSE;
    JsonParser *p = json_parser_new();
    GError *err = NULL;
    if (!json_parser_load_from_data(p, data, len, &err)) {
        g_clear_error(&err); g_free(data); g_object_unref(p); return FALSE;
    }
    JsonObject *root = json_node_get_object(json_parser_get_root(p));
    gboolean ai = FALSE;
    if (json_object_has_member(root, "default_mode")) {
        const char *v = json_object_get_string_member(root, "default_mode");
        ai = (v && g_strcmp0(v, "ai") == 0);
    }
    g_free(data); g_object_unref(p);
    return ai;
}

/* ── 搜索结果类型 ── */
typedef enum {
    RESULT_APP,
    RESULT_SETTING,
    RESULT_WEB,
    RESULT_AI,
} SearchResultType;

typedef struct {
    SearchResultType type;
    char *title;
    char *subtitle;
    char *icon_name;
    char *action_data;
} SearchResultItem;

static void search_result_item_free(SearchResultItem *item) {
    g_free(item->title);
    g_free(item->subtitle);
    g_free(item->icon_name);
    g_free(item->action_data);
    g_free(item);
}

/* ── 设置项索引 ── */
typedef struct {
    const char *name;
    const char *icon;
    const char *keywords;
    const char *action;
} SettingEntry;

static const SettingEntry builtin_settings[] = {
    {"Wi-Fi",              "network-wireless-symbolic",     "wifi 无线网络 网络",       "settings:wifi"},
    {"蓝牙",              "bluetooth-symbolic",            "蓝牙 bluetooth",           "settings:bluetooth"},
    {"显示",              "preferences-desktop-display-symbolic", "屏幕 亮度 显示 display brightness", "settings:display"},
    {"声音",              "audio-volume-high-symbolic",     "声音 音量 音频 sound volume", "settings:sound"},
    {"电池",              "battery-full-symbolic",          "电池 电量 充电 battery power", "settings:battery"},
    {"存储",              "drive-harddisk-symbolic",        "存储 空间 磁盘 storage disk", "settings:storage"},
    {"应用管理",          "application-x-executable-symbolic", "应用 app 程序 管理",     "settings:apps"},
    {"关于手机",          "phone-symbolic",                 "关于 系统 版本 about device", "settings:about"},
    {"开发者选项",        "preferences-other-symbolic",     "开发者 developer usb 调试", "settings:developer"},
    {"日期和时间",        "preferences-system-time-symbolic", "日期 时间 时区 date time", "settings:datetime"},
    {"语言和输入法",      "preferences-desktop-locale-symbolic", "语言 输入法 language keyboard", "settings:language"},
    {"辅助功能",          "preferences-desktop-accessibility-symbolic", "辅助 无障碍 accessibility", "settings:accessibility"},
    {"壁纸",              "preferences-desktop-wallpaper-symbolic", "壁纸 背景 wallpaper",  "settings:wallpaper"},
    {"通知",              "preferences-system-notifications-symbolic", "通知 notification",  "settings:notifications"},
    {"隐私和安全",        "preferences-system-privacy-symbolic", "隐私 安全 锁屏 privacy security", "settings:privacy"},
    {"网络",              "network-workgroup-symbolic",     "网络 移动数据 流量 network data", "settings:network"},
    {"NFC",              "nfc-symbolic",                   "nfc 近场通信",              "settings:nfc"},
    {"个人热点",          "network-wireless-hotspot-symbolic", "热点 tethering hotspot",  "settings:hotspot"},
    {"AI 助手",          "system-run-symbolic",             "ai 人工智能 助手 assistant", "settings:ai"},
};

#define NUM_SETTINGS (sizeof(builtin_settings) / sizeof(builtin_settings[0]))

/* ── 内部状态 ── */
struct _WjzSearchOverlay {
    GtkWidget        parent;
    GtkWidget       *backdrop;
    GtkWidget       *content_box;
    GtkWidget       *search_entry;
    GtkWidget       *mode_toggle;
    GtkWidget       *mode_label;
    GtkWidget       *result_scroll;
    GtkWidget       *result_list;
    GtkWidget       *ai_chat_box;
    GtkWidget       *ai_input_bar;
    GtkWidget       *ai_input;
    GtkWidget       *ai_send_btn;
    GtkWidget       *loading_spinner;
    WjzAppManager   *app_mgr;
    WjzCapsule      *capsule;
    WjzAiBackend    *ai;
    GPtrArray       *all_apps;
    gboolean         visible;
    gboolean         ai_mode;
    guint            search_debounce;
    GPtrArray       *chat_messages;
    GPtrArray       *results;
};

G_DEFINE_TYPE(WjzSearchOverlay, wjz_search_overlay, GTK_TYPE_WIDGET)

extern void wjz_shell_launch_app(const WjzAppInfo *info);

/* ── 辅助函数 ── */
static char *utf8_casefold(const char *s) {
    if (!s) return g_strdup("");
    char *fold = g_utf8_casefold(s, -1);
    char *result = g_strdup(fold);
    g_free(fold);
    return result;
}

static gboolean match_keywords(const char *query, const char *keywords) {
    if (!query || !keywords) return FALSE;
    char *q = utf8_casefold(query);
    char *kw = utf8_casefold(keywords);
    gboolean match = (strstr(kw, q) != NULL);
    g_free(q); g_free(kw);
    return match;
}

static gboolean match_text(const char *query, const char *text) {
    if (!query || !text) return FALSE;
    char *q = utf8_casefold(query);
    char *t = utf8_casefold(text);
    gboolean match = (strstr(t, q) != NULL);
    g_free(q); g_free(t);
    return match;
}

/* ── 刷新应用列表 ── */
static void wjz_launcher_refresh_apps(WjzSearchOverlay *self) {
    if (self->all_apps) g_ptr_array_free(self->all_apps, TRUE);
    self->all_apps = wjz_app_manager_list_all(self->app_mgr);
}

/* ── 结果列表管理 ── */
static void clear_results(WjzSearchOverlay *self) {
    if (self->results) {
        for (guint i = 0; i < self->results->len; i++)
            search_result_item_free(g_ptr_array_index(self->results, i));
        g_ptr_array_free(self->results, TRUE);
    }
    self->results = g_ptr_array_new_with_free_func(NULL);
}

static void add_result(WjzSearchOverlay *self, SearchResultType type,
                        const char *title, const char *subtitle,
                        const char *icon, const char *action) {
    SearchResultItem *item = g_new0(SearchResultItem, 1);
    item->type = type;
    item->title = g_strdup(title);
    item->subtitle = g_strdup(subtitle);
    item->icon_name = g_strdup(icon);
    item->action_data = g_strdup(action);
    g_ptr_array_add(self->results, item);
}

/* ── UI 构建 ── */
static GtkWidget *build_result_row(SearchResultItem *item) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(row, "search-result-row");
    gtk_widget_set_margin_start(row, 16);
    gtk_widget_set_margin_end(row, 16);
    gtk_widget_set_margin_top(row, 6);
    gtk_widget_set_margin_bottom(row, 6);

    GtkWidget *icon = gtk_image_new_from_icon_name(item->icon_name);
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 32);
    gtk_widget_set_valign(icon, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(row), icon);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(vbox, TRUE);

    GtkWidget *title = gtk_label_new(item->title);
    gtk_widget_add_css_class(title, "search-result-title");
    gtk_widget_set_halign(title, GTK_ALIGN_START);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_label_set_single_line_mode(GTK_LABEL(title), TRUE);
    gtk_box_append(GTK_BOX(vbox), title);

    if (item->subtitle && item->subtitle[0]) {
        GtkWidget *sub = gtk_label_new(item->subtitle);
        gtk_widget_add_css_class(sub, "search-result-subtitle");
        gtk_widget_set_halign(sub, GTK_ALIGN_START);
        gtk_label_set_ellipsize(GTK_LABEL(sub), PANGO_ELLIPSIZE_END);
        gtk_label_set_single_line_mode(GTK_LABEL(sub), TRUE);
        gtk_box_append(GTK_BOX(vbox), sub);
    }
    gtk_box_append(GTK_BOX(row), vbox);

    const char *tag_text = NULL;
    const char *tag_class = NULL;
    switch (item->type) {
    case RESULT_APP:     tag_text = "应用"; tag_class = "search-tag-app"; break;
    case RESULT_SETTING: tag_text = "设置"; tag_class = "search-tag-setting"; break;
    case RESULT_WEB:     tag_text = "网页"; tag_class = "search-tag-web"; break;
    case RESULT_AI:      tag_text = "AI";  tag_class = "search-tag-ai"; break;
    }
    if (tag_text) {
        GtkWidget *tag = gtk_label_new(tag_text);
        gtk_widget_add_css_class(tag, tag_class);
        gtk_widget_set_valign(tag, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(row), tag);
    }

    g_object_set_data(G_OBJECT(row), "result-item", item);
    return row;
}

static void rebuild_result_list(WjzSearchOverlay *self) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(self->result_list)) != NULL)
        gtk_widget_unparent(child);

    if (!self->results || self->results->len == 0) {
        GtkWidget *empty = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_widget_set_valign(empty, GTK_ALIGN_CENTER);
        gtk_widget_set_vexpand(empty, TRUE);
        GtkWidget *icon = gtk_image_new_from_icon_name("edit-find-symbolic");
        gtk_image_set_pixel_size(GTK_IMAGE(icon), 48);
        gtk_widget_add_css_class(icon, "search-empty-icon");
        gtk_box_append(GTK_BOX(empty), icon);
        GtkWidget *label = gtk_label_new("输入关键词开始搜索");
        gtk_widget_add_css_class(label, "search-empty-label");
        gtk_box_append(GTK_BOX(empty), label);
        gtk_box_append(GTK_BOX(self->result_list), empty);
        return;
    }

    const char *group_names[] = {"应用", "设置", "网页搜索", "AI 回答"};
    for (int g = 0; g < 4; g++) {
        gboolean has_group = FALSE;
        for (guint i = 0; i < self->results->len; i++) {
            SearchResultItem *item = g_ptr_array_index(self->results, i);
            if ((int)item->type == g) { has_group = TRUE; break; }
        }
        if (!has_group) continue;

        GtkWidget *header = gtk_label_new(group_names[g]);
        gtk_widget_add_css_class(header, "search-group-header");
        gtk_widget_set_margin_start(header, 20);
        gtk_widget_set_margin_top(header, 12);
        gtk_widget_set_halign(header, GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(self->result_list), header);

        for (guint i = 0; i < self->results->len; i++) {
            SearchResultItem *item = g_ptr_array_index(self->results, i);
            if ((int)item->type != g) continue;
            GtkWidget *row = build_result_row(item);
            gtk_box_append(GTK_BOX(self->result_list), row);
        }
    }
}

/* ── 本地搜索逻辑 ── */
static void perform_local_search(WjzSearchOverlay *self, const char *query) {
    clear_results(self);
    if (!query || !query[0]) {
        rebuild_result_list(self);
        return;
    }

    if (self->all_apps) {
        for (guint i = 0; i < self->all_apps->len; i++) {
            const WjzAppInfo *a = g_ptr_array_index(self->all_apps, i);
            if (match_text(query, a->display_name) || match_text(query, a->name)) {
                const char *icon = a->icon_name && a->icon_name[0]
                    ? a->icon_name : "application-x-executable-symbolic";
                char *sub = g_strdup_printf("%s · %s",
                    wjz_app_type_str(a->type), a->name);
                add_result(self, RESULT_APP, a->display_name, sub, icon, a->name);
                g_free(sub);
            }
        }
    }

    for (guint i = 0; i < NUM_SETTINGS; i++) {
        if (match_text(query, builtin_settings[i].name) ||
            match_keywords(query, builtin_settings[i].keywords)) {
            add_result(self, RESULT_SETTING,
                       builtin_settings[i].name, "系统设置",
                       builtin_settings[i].icon,
                       builtin_settings[i].action);
        }
    }

    if (!self->ai_mode) {
        char *web_label = g_strdup_printf("搜索 \"%s\"", query);
        add_result(self, RESULT_WEB, web_label, "使用默认搜索引擎",
                   "web-browser-symbolic", query);
        g_free(web_label);
    }

    rebuild_result_list(self);
}

/* ── AI 对话渲染 ── */
static void render_chat_messages(WjzSearchOverlay *self) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(self->ai_chat_box)) != NULL)
        gtk_widget_unparent(child);

    for (guint i = 0; i < self->chat_messages->len; i++) {
        WjzChatMessage *msg = g_ptr_array_index(self->chat_messages, i);

        GtkWidget *bubble_wrap = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_margin_top(bubble_wrap, 4);
        gtk_widget_set_margin_bottom(bubble_wrap, 4);

        GtkWidget *bubble = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_add_css_class(bubble, msg->is_user ? "chat-bubble-user" : "chat-bubble-ai");
        gtk_widget_set_margin_start(bubble, msg->is_user ? 60 : 16);
        gtk_widget_set_margin_end(bubble, msg->is_user ? 16 : 60);

        GtkWidget *label = gtk_label_new(msg->content);
        gtk_widget_add_css_class(label, msg->is_user ? "chat-text-user" : "chat-text-ai");
        gtk_label_set_wrap(GTK_LABEL(label), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
        gtk_widget_set_halign(label, GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(bubble), label);

        if (!msg->is_user && msg->action_type && msg->action_type[0]) {
            GtkWidget *action_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
            gtk_widget_add_css_class(action_box, "chat-action-box");

            GtkWidget *action_icon = gtk_image_new_from_icon_name("system-run-symbolic");
            gtk_image_set_pixel_size(GTK_IMAGE(action_icon), 14);
            gtk_box_append(GTK_BOX(action_box), action_icon);

            char *action_text = g_strdup_printf("正在执行: %s", msg->action_type);
            GtkWidget *action_label = gtk_label_new(action_text);
            gtk_widget_add_css_class(action_label, "chat-action-label");
            gtk_box_append(GTK_BOX(action_box), action_label);
            g_free(action_text);

            if (msg->action_progress >= 0 && msg->action_progress <= 100) {
                GtkWidget *prog = gtk_progress_bar_new();
                gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(prog), msg->action_progress / 100.0);
                gtk_widget_set_size_request(prog, 120, 4);
                gtk_widget_add_css_class(prog, "chat-action-progress");
                gtk_box_append(GTK_BOX(action_box), prog);
            }

            gtk_box_append(GTK_BOX(bubble), action_box);
        }

        if (msg->is_user)
            gtk_widget_set_halign(bubble_wrap, GTK_ALIGN_END);
        else
            gtk_widget_set_halign(bubble_wrap, GTK_ALIGN_START);

        gtk_box_append(GTK_BOX(bubble_wrap), bubble);
        gtk_box_append(GTK_BOX(self->ai_chat_box), bubble_wrap);
    }

    GtkWidget *scrolled = gtk_widget_get_parent(self->ai_chat_box);
    if (GTK_IS_SCROLLED_WINDOW(scrolled)) {
        GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scrolled));
        gtk_adjustment_set_value(adj, gtk_adjustment_get_upper(adj));
    }
}

/* ── AI 操作回调 ── */
static void on_ai_action(WjzChatMessage *msg, gpointer data) {
    WjzSearchOverlay *self = data;
    if (msg->action_type && msg->action_type[0]) {
        char *cap_title = g_strdup_printf("AI · %s", msg->action_type);
        wjz_capsule_set_ai_progress(self->capsule, cap_title,
                                     msg->action_desc ? msg->action_desc : "执行中...",
                                     msg->action_progress);
        g_free(cap_title);
    }
    render_chat_messages(self);
}

static void on_ai_done(WjzChatMessage *msg, gpointer data) {
    WjzSearchOverlay *self = data;
    wjz_capsule_clear_ai_progress(self->capsule);
    render_chat_messages(self);
}

static void on_ai_stream_chunk(const char *chunk, gpointer data) {
    WjzSearchOverlay *self = data;
    if (self->chat_messages->len > 0) {
        WjzChatMessage *last = g_ptr_array_index(self->chat_messages,
                                                   self->chat_messages->len - 1);
        if (!last->is_user) {
            char *new_content = g_strdup_printf("%s%s", last->content ? last->content : "", chunk);
            g_free(last->content);
            last->content = new_content;
            render_chat_messages(self);
        }
    }
}

/* ── 发送 AI 消息 ── */
static void send_ai_message(WjzSearchOverlay *self, const char *text) {
    if (!text || !text[0]) return;

    WjzChatMessage *user_msg = wjz_chat_message_new(text, TRUE);
    g_ptr_array_add(self->chat_messages, user_msg);

    WjzChatMessage *ai_msg = wjz_chat_message_new("", FALSE);
    g_ptr_array_add(self->chat_messages, ai_msg);

    render_chat_messages(self);

    wjz_capsule_set_ai_progress(self->capsule, "AI 思考中", "正在处理你的请求...", 0);

    wjz_ai_backend_send(self->ai, self->chat_messages, ai_msg,
                         on_ai_action, on_ai_done, on_ai_stream_chunk, self);
}

/* ── 搜索输入变化 ── */
static gboolean search_debounce_cb(gpointer data) {
    WjzSearchOverlay *self = data;
    self->search_debounce = 0;
    const char *query = gtk_editable_get_text(GTK_EDITABLE(self->search_entry));
    if (self->ai_mode) {
        clear_results(self);
        rebuild_result_list(self);
    } else {
        perform_local_search(self, query);
    }
    return G_SOURCE_REMOVE;
}

static void on_search_changed(GtkSearchEntry *e, gpointer data) {
    WjzSearchOverlay *self = data;
    if (self->search_debounce) g_source_remove(self->search_debounce);
    self->search_debounce = g_timeout_add(150, search_debounce_cb, self);
}

/* ── 搜索激活（回车） ── */
static void on_search_activate(GtkSearchEntry *e, gpointer data) {
    WjzSearchOverlay *self = data;
    const char *query = gtk_editable_get_text(GTK_EDITABLE(self->search_entry));

    if (self->ai_mode) {
        send_ai_message(self, query);
        gtk_editable_set_text(GTK_EDITABLE(self->search_entry), "");
    } else if (self->results && self->results->len > 0) {
        SearchResultItem *first = g_ptr_array_index(self->results, 0);
        if (first->type == RESULT_APP) {
            for (guint i = 0; i < self->all_apps->len; i++) {
                const WjzAppInfo *a = g_ptr_array_index(self->all_apps, i);
                if (g_strcmp0(a->name, first->action_data) == 0) {
                    wjz_shell_launch_app(a);
                    wjz_search_overlay_hide(self);
                    return;
                }
            }
        } else if (first->type == RESULT_SETTING) {
            char *cmd = g_strdup_printf("wjzos-settings %s &", first->action_data);
            g_spawn_command_line_async(cmd, NULL);
            g_free(cmd);
            wjz_search_overlay_hide(self);
        } else if (first->type == RESULT_WEB) {
            char *escaped = g_uri_escape_string(query, NULL, TRUE);
            char *url = g_strdup_printf("https://www.google.com/search?q=%s", escaped);
            char *cmd = g_strdup_printf("xdg-open '%s' &", url);
            g_spawn_command_line_async(cmd, NULL);
            g_free(cmd); g_free(url); g_free(escaped);
            wjz_search_overlay_hide(self);
        }
    }
}

/* ── 模式切换 ── */
static void on_mode_toggle(GtkButton *btn, gpointer data) {
    WjzSearchOverlay *self = data;
    self->ai_mode = !self->ai_mode;

    if (self->ai_mode) {
        gtk_button_set_label(btn, "🤖 AI");
        gtk_widget_add_css_class(GTK_WIDGET(btn), "mode-ai");
        gtk_widget_remove_css_class(GTK_WIDGET(btn), "mode-search");
        gtk_label_set_text(GTK_LABEL(self->mode_label), "AI 模式 · 输入问题或指令");
        gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(self->search_entry),
                                               "问我任何事，或让我操作手机...");
        gtk_widget_set_visible(gtk_widget_get_parent(self->ai_chat_box), TRUE);
        gtk_widget_set_visible(self->ai_input_bar, TRUE);
        gtk_widget_set_visible(self->result_scroll, FALSE);
    } else {
        gtk_button_set_label(btn, "🔍 搜索");
        gtk_widget_add_css_class(GTK_WIDGET(btn), "mode-search");
        gtk_widget_remove_css_class(GTK_WIDGET(btn), "mode-ai");
        gtk_label_set_text(GTK_LABEL(self->mode_label), "搜索模式 · App 和设置优先");
        gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(self->search_entry),
                                               "搜索应用、设置...");
        gtk_widget_set_visible(gtk_widget_get_parent(self->ai_chat_box), FALSE);
        gtk_widget_set_visible(self->ai_input_bar, FALSE);
        gtk_widget_set_visible(self->result_scroll, TRUE);
    }

    const char *query = gtk_editable_get_text(GTK_EDITABLE(self->search_entry));
    if (!self->ai_mode) perform_local_search(self, query);
}

/* ── 结果行点击 ── */
static void on_result_clicked(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    WjzSearchOverlay *self = data;
    GtkWidget *row = GTK_WIDGET(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g)));
    SearchResultItem *item = g_object_get_data(G_OBJECT(row), "result-item");
    if (!item) return;

    switch (item->type) {
    case RESULT_APP:
        for (guint i = 0; i < self->all_apps->len; i++) {
            const WjzAppInfo *a = g_ptr_array_index(self->all_apps, i);
            if (g_strcmp0(a->name, item->action_data) == 0) {
                wjz_shell_launch_app(a);
                wjz_search_overlay_hide(self);
                return;
            }
        }
        break;
    case RESULT_SETTING: {
        char *cmd = g_strdup_printf("wjzos-settings %s &", item->action_data);
        g_spawn_command_line_async(cmd, NULL);
        g_free(cmd);
        wjz_search_overlay_hide(self);
        break;
    }
    case RESULT_WEB: {
        char *escaped = g_uri_escape_string(item->action_data, NULL, TRUE);
        char *url = g_strdup_printf("https://www.google.com/search?q=%s", escaped);
        char *cmd = g_strdup_printf("xdg-open '%s' &", url);
        g_spawn_command_line_async(cmd, NULL);
        g_free(cmd); g_free(url); g_free(escaped);
        wjz_search_overlay_hide(self);
        break;
    }
    case RESULT_AI:
        self->ai_mode = TRUE;
        on_mode_toggle(GTK_BUTTON(self->mode_toggle), self);
        gtk_editable_set_text(GTK_EDITABLE(self->search_entry), item->action_data);
        on_search_activate(GTK_SEARCH_ENTRY(self->search_entry), self);
        break;
    }
}

/* ── AI 发送按钮 ── */
static void on_ai_send(GtkButton *btn, gpointer data) {
    WjzSearchOverlay *self = data;
    const char *text = gtk_editable_get_text(GTK_EDITABLE(self->ai_input));
    if (text && text[0]) {
        send_ai_message(self, text);
        gtk_editable_set_text(GTK_EDITABLE(self->ai_input), "");
    }
}

/* ── 背景点击关闭 ── */
static void on_backdrop_click(GtkGestureClick *g, int n, double x, double y, gpointer data) {
    wjz_search_overlay_hide(data);
}

/* ── 构建 UI ── */
static void wjz_search_overlay_init(WjzSearchOverlay *self) {
    self->results = g_ptr_array_new_with_free_func(NULL);
    self->chat_messages = g_ptr_array_new_with_free_func((GDestroyNotify)wjz_chat_message_free);
    self->ai = wjz_ai_backend_new();
    self->ai_mode = read_default_ai_mode();

    GtkWidget *overlay = gtk_overlay_new();
    gtk_widget_add_css_class(overlay, "search-overlay-bg");
    gtk_widget_set_parent(overlay, GTK_WIDGET(self));

    self->backdrop = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(self->backdrop, "search-backdrop");
    gtk_widget_set_vexpand(self->backdrop, TRUE);
    gtk_widget_set_hexpand(self->backdrop, TRUE);
    GtkGestureClick *bg_click = GTK_GESTURE_CLICK(gtk_gesture_click_new());
    g_signal_connect(bg_click, "pressed", G_CALLBACK(on_backdrop_click), self);
    gtk_widget_add_controller(self->backdrop, GTK_EVENT_CONTROLLER(bg_click));
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), self->backdrop);

    self->content_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(self->content_box, "search-content");
    gtk_widget_set_valign(self->content_box, GTK_ALIGN_START);
    gtk_widget_set_vexpand(self->content_box, TRUE);
    gtk_widget_set_margin_start(self->content_box, 12);
    gtk_widget_set_margin_end(self->content_box, 12);
    gtk_widget_set_margin_top(self->content_box, 48);

    /* 搜索栏 */
    GtkWidget *search_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(search_bar, "search-bar");
    gtk_widget_set_margin_bottom(search_bar, 8);

    self->search_entry = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(self->search_entry),
                                           "搜索应用、设置...");
    gtk_widget_add_css_class(self->search_entry, "search-input");
    gtk_widget_set_hexpand(self->search_entry, TRUE);
    g_signal_connect(self->search_entry, "search-changed", G_CALLBACK(on_search_changed), self);
    g_signal_connect(self->search_entry, "activate", G_CALLBACK(on_search_activate), self);
    gtk_box_append(GTK_BOX(search_bar), self->search_entry);

    self->mode_toggle = gtk_button_new_with_label("🔍 搜索");
    gtk_widget_add_css_class(self->mode_toggle, "mode-toggle");
    gtk_widget_add_css_class(self->mode_toggle, "mode-search");
    g_signal_connect(self->mode_toggle, "clicked", G_CALLBACK(on_mode_toggle), self);
    gtk_box_append(GTK_BOX(search_bar), self->mode_toggle);

    gtk_box_append(GTK_BOX(self->content_box), search_bar);

    self->mode_label = gtk_label_new("搜索模式 · App 和设置优先");
    gtk_widget_add_css_class(self->mode_label, "search-mode-label");
    gtk_widget_set_margin_start(self->mode_label, 4);
    gtk_widget_set_margin_bottom(self->mode_label, 8);
    gtk_widget_set_halign(self->mode_label, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(self->content_box), self->mode_label);

    /* 结果滚动区域 */
    self->result_scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(self->result_scroll, TRUE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(self->result_scroll),
                                    GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    self->result_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(self->result_scroll), self->result_list);
    gtk_box_append(GTK_BOX(self->content_box), self->result_scroll);

    /* AI 对话区域 */
    GtkWidget *ai_scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(ai_scroll, TRUE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(ai_scroll),
                                    GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *ai_chat_inner = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_top(ai_chat_inner, 8);
    gtk_widget_set_margin_bottom(ai_chat_inner, 8);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(ai_scroll), ai_chat_inner);
    gtk_widget_set_visible(ai_scroll, FALSE);
    self->ai_chat_box = ai_chat_inner;
    gtk_box_append(GTK_BOX(self->content_box), ai_scroll);

    /* AI 输入栏 */
    self->ai_input_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(self->ai_input_bar, "ai-input-bar");
    gtk_widget_set_visible(self->ai_input_bar, FALSE);

    self->ai_input = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(self->ai_input), "输入指令，如 '打开设置' '编辑文件...'");
    gtk_widget_add_css_class(self->ai_input, "ai-input");
    gtk_widget_set_hexpand(self->ai_input, TRUE);
    g_signal_connect(self->ai_input, "activate", G_CALLBACK(on_ai_send), self);
    gtk_box_append(GTK_BOX(self->ai_input_bar), self->ai_input);

    self->ai_send_btn = gtk_button_new_from_icon_name("send-symbolic");
    gtk_widget_add_css_class(self->ai_send_btn, "ai-send-btn");
    g_signal_connect(self->ai_send_btn, "clicked", G_CALLBACK(on_ai_send), self);
    gtk_box_append(GTK_BOX(self->ai_input_bar), self->ai_send_btn);

    gtk_box_append(GTK_BOX(self->content_box), self->ai_input_bar);

    /* 应用默认模式 */
    if (self->ai_mode) {
        gtk_button_set_label(GTK_BUTTON(self->mode_toggle), "🤖 AI");
        gtk_widget_add_css_class(self->mode_toggle, "mode-ai");
        gtk_widget_remove_css_class(self->mode_toggle, "mode-search");
        gtk_label_set_text(GTK_LABEL(self->mode_label), "AI 模式 · 输入问题或指令");
        gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(self->search_entry),
                                               "问我任何事，或让我操作手机...");
        gtk_widget_set_visible(gtk_widget_get_parent(self->ai_chat_box), TRUE);
        gtk_widget_set_visible(self->ai_input_bar, TRUE);
        gtk_widget_set_visible(self->result_scroll, FALSE);
    }

    perform_local_search(self, "");

    gtk_overlay_set_child(GTK_OVERLAY(overlay), self->content_box);
}

static void wjz_search_overlay_dispose(GObject *obj) {
    WjzSearchOverlay *self = WJZ_SEARCH_OVERLAY(obj);
    if (self->search_debounce) { g_source_remove(self->search_debounce); self->search_debounce = 0; }
    clear_results(self);
    if (self->chat_messages) { g_ptr_array_free(self->chat_messages, TRUE); self->chat_messages = NULL; }
    if (self->ai) { g_object_unref(self->ai); self->ai = NULL; }
    GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(self));
    if (child) gtk_widget_unparent(child);
    G_OBJECT_CLASS(wjz_search_overlay_parent_class)->dispose(obj);
}

static void wjz_search_overlay_class_init(WjzSearchOverlayClass *klass) {
    G_OBJECT_CLASS(klass)->dispose = wjz_search_overlay_dispose;
}

/* ── Public API ── */

WjzSearchOverlay *wjz_search_overlay_new(WjzAppManager *mgr, WjzCapsule *capsule) {
    WjzSearchOverlay *self = g_object_new(WJZ_TYPE_SEARCH_OVERLAY, NULL);
    self->app_mgr = mgr;
    self->capsule = capsule;
    return self;
}

void wjz_search_overlay_show(WjzSearchOverlay *self) {
    g_return_if_fail(WJZ_IS_SEARCH_OVERLAY(self));
    self->visible = TRUE;
    gtk_widget_set_visible(GTK_WIDGET(self), TRUE);
    wjz_launcher_refresh_apps(self);

    self->ai_mode = read_default_ai_mode();

    if (self->ai_mode) {
        gtk_button_set_label(GTK_BUTTON(self->mode_toggle), "🤖 AI");
        gtk_widget_add_css_class(self->mode_toggle, "mode-ai");
        gtk_widget_remove_css_class(self->mode_toggle, "mode-search");
        gtk_label_set_text(GTK_LABEL(self->mode_label), "AI 模式 · 输入问题或指令");
        gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(self->search_entry),
                                               "问我任何事，或让我操作手机...");
        gtk_widget_set_visible(gtk_widget_get_parent(self->ai_chat_box), TRUE);
        gtk_widget_set_visible(self->ai_input_bar, TRUE);
        gtk_widget_set_visible(self->result_scroll, FALSE);
    } else {
        gtk_button_set_label(GTK_BUTTON(self->mode_toggle), "🔍 搜索");
        gtk_widget_add_css_class(self->mode_toggle, "mode-search");
        gtk_widget_remove_css_class(self->mode_toggle, "mode-ai");
        gtk_label_set_text(GTK_LABEL(self->mode_label), "搜索模式 · App 和设置优先");
        gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(self->search_entry),
                                               "搜索应用、设置...");
        gtk_widget_set_visible(gtk_widget_get_parent(self->ai_chat_box), FALSE);
        gtk_widget_set_visible(self->ai_input_bar, FALSE);
        gtk_widget_set_visible(self->result_scroll, TRUE);
    }

    gtk_widget_grab_focus(self->search_entry);
    gtk_editable_set_text(GTK_EDITABLE(self->search_entry), "");
    if (!self->ai_mode) perform_local_search(self, "");
}

void wjz_search_overlay_hide(WjzSearchOverlay *self) {
    g_return_if_fail(WJZ_IS_SEARCH_OVERLAY(self));
    self->visible = FALSE;
    gtk_widget_set_visible(GTK_WIDGET(self), FALSE);
}

gboolean wjz_search_overlay_is_visible(WjzSearchOverlay *self) {
    return self->visible;
}

void wjz_search_overlay_set_text(WjzSearchOverlay *self, const char *text) {
    g_return_if_fail(WJZ_IS_SEARCH_OVERLAY(self));
    gtk_editable_set_text(GTK_EDITABLE(self->search_entry), text ? text : "");
}
