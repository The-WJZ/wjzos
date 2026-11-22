/*
 * WJZOS Shell — screen-settings.c
 *
 * 屏幕内屏幕 / 悬浮窗大小设置
 * - 管理悬浮窗口尺寸 (支持 Wine/Windows 应用、Waydroid 应用)
 * - 尺寸选择器带10秒超时恢复
 * - 预设常用分辨率
 */

#include "screen-settings.h"
#include "dialog.h"
#include <json-glib/json-glib.h>
#include <string.h>

/* ── 预设分辨率 ── */
static const WjzScreenPreset screen_presets[] = {
    {"手机全屏",     "720×1440 (PinePhone 原生)",     720,  1440, FALSE},
    {"手机半屏",     "720×720 (上下分屏)",            720,  720,  FALSE},
    {"平板模式",     "1024×768 (横屏平板)",           1024, 768,  FALSE},
    {"小悬浮窗",     "400×300 (悬浮小窗)",            400,  300,  TRUE},
    {"中悬浮窗",     "600×450 (悬浮中窗)",            600,  450,  TRUE},
    {"大悬浮窗",     "800×600 (悬浮大窗)",            800,  600,  TRUE},
    {"电脑窗口",     "1024×768 (类 PC 体验)",         1024, 768,  TRUE},
    {"宽屏窗口",     "1280×720 (16:9 宽屏)",          1280, 720,  TRUE},
    {"4:3 窗口",     "800×600 (传统比例)",            800,  600,  TRUE},
    {"自适应",       "跟随应用请求的大小",              0,    0,    FALSE},
};

const WjzScreenPreset *wjz_screen_settings_get_presets(int *count) {
    if (count) *count = sizeof(screen_presets) / sizeof(screen_presets[0]);
    return screen_presets;
}

/* ── 内部结构 ── */
struct _WjzScreenSettings {
    GtkWidget parent;
    WjzDialog *dialog;          /* 复用对话框组件 */

    /* 悬浮窗配置存储路径 */
    char *config_path;

    /* 尺寸选择回调 */
    WjzScreenSettingsCallback pending_callback;
    gpointer                  pending_user_data;
    int                       pending_current_w;
    int                       pending_current_h;
};

G_DEFINE_TYPE(WjzScreenSettings, wjz_screen_settings, GTK_TYPE_WIDGET)

static void wjz_screen_settings_init(WjzScreenSettings *self) {
    self->dialog = wjz_dialog_new();
    self->config_path = g_strdup("/opt/wjzos/config/floating-windows.json");
    gtk_widget_set_parent(GTK_WIDGET(self->dialog), GTK_WIDGET(self));
}

static void wjz_screen_settings_dispose(GObject *obj) {
    WjzScreenSettings *self = WJZ_SCREEN_SETTINGS(obj);
    if (self->dialog) { gtk_widget_unparent(GTK_WIDGET(self->dialog)); self->dialog = NULL; }
    g_free(self->config_path);
    self->config_path = NULL;
    G_OBJECT_CLASS(wjz_screen_settings_parent_class)->dispose(obj);
}

static void wjz_screen_settings_class_init(WjzScreenSettingsClass *klass) {
    G_OBJECT_CLASS(klass)->dispose = wjz_screen_settings_dispose;
}

WjzScreenSettings *wjz_screen_settings_new(void) {
    return g_object_new(WJZ_TYPE_SCREEN_SETTINGS, NULL);
}

/* ── 加载/保存悬浮窗配置 ── */
static JsonObject *load_floating_config(WjzScreenSettings *self) {
    gchar *content = NULL;
    gsize len = 0;
    GError *err = NULL;
    JsonParser *p = json_parser_new();

    if (g_file_get_contents(self->config_path, &content, &len, &err) &&
        json_parser_load_from_data(p, content, len, &err)) {
        JsonObject *root = json_object_ref(
            json_node_get_object(json_parser_get_root(p)));
        g_free(content);
        g_object_unref(p);
        return root;
    }
    if (err) g_clear_error(&err);
    g_free(content);
    g_object_unref(p);
    return json_object_new();
}

static void save_floating_config(WjzScreenSettings *self, JsonObject *root) {
    JsonGenerator *g = json_generator_new();
    JsonNode *n = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(n, root);
    json_generator_set_root(g, n);
    json_generator_set_pretty(g, TRUE);
    gchar *str = json_generator_to_data(g, NULL);
    g_mkdir_with_parents("/opt/wjzos/config", 0755);
    FILE *f = fopen(self->config_path, "w");
    if (f) { fputs(str, f); fclose(f); }
    g_free(str);
    json_node_free(n);
    g_object_unref(g);
}

/* ── 尺寸选择回调包装 ── */
typedef struct {
    WjzScreenSettings *settings;
    int preset_index;
} SizeCallbackData;

static void on_size_selected(int button_index, gpointer d) {
    SizeCallbackData *data = d;
    WjzScreenSettings *self = data->settings;
    int idx = data->preset_index;

    (void)button_index; /* 按钮索引在这里无用，用预设索引 */

    if (idx >= 0 && idx < (int)(sizeof(screen_presets) / sizeof(screen_presets[0]))) {
        if (self->pending_callback) {
            self->pending_callback(&screen_presets[idx], self->pending_user_data);
        }
    }
    g_free(data);
}

/* ── 超时恢复回调 ── */
static void on_size_timeout(gpointer d) {
    WjzScreenSettings *self = d;
    /* 超时 = 恢复原尺寸，不执行任何变更 */
    if (self->pending_callback) {
        /* 传 NULL 表示超时恢复 */
        self->pending_callback(NULL, self->pending_user_data);
    }
}

/* ── 显示悬浮窗大小选择器 ── */
void wjz_screen_settings_show_size_picker(WjzScreenSettings *self,
                                           GtkWindow *parent,
                                           const char *app_name,
                                           int current_width,
                                           int current_height,
                                           WjzScreenSettingsCallback callback,
                                           gpointer user_data)
{
    g_return_if_fail(WJZ_IS_SCREEN_SETTINGS(self));

    self->pending_callback = callback;
    self->pending_user_data = user_data;
    self->pending_current_w = current_width;
    self->pending_current_h = current_height;

    int num_presets = sizeof(screen_presets) / sizeof(screen_presets[0]);

    /* 构建选项 */
    WjzDialogOption *options = g_new0(WjzDialogOption, num_presets);
    for (int i = 0; i < num_presets; i++) {
        /* 构建标签：名称 + 分辨率 + 当前标记 */
        char label[128];
        if (screen_presets[i].width > 0) {
            snprintf(label, sizeof(label), "%s  (%dx%d)%s",
                screen_presets[i].name,
                screen_presets[i].width, screen_presets[i].height,
                (screen_presets[i].width == current_width &&
                 screen_presets[i].height == current_height) ? " ← 当前" : "");
        } else {
            snprintf(label, sizeof(label), "%s%s",
                screen_presets[i].name,
                (current_width == 0 && current_height == 0) ? " ← 当前" : "");
        }

        options[i].label = label;
        options[i].style_class = NULL;
        options[i].callback = on_size_selected;

        SizeCallbackData *cb_data = g_new0(SizeCallbackData, 1);
        cb_data->settings = self;
        cb_data->preset_index = i;
        options[i].user_data = cb_data;
    }

    /* 构建标题 */
    char title[128];
    snprintf(title, sizeof(title), "设置窗口大小");
    char body[256];
    snprintf(body, sizeof(body), "为「%s」选择窗口大小\n当前: %dx%d",
        app_name ? app_name : "应用",
        current_width, current_height);

    /* 对话框配置 */
    WjzDialogConfig config = {
        .title = title,
        .body = body,
        .icon_name = "preferences-desktop-display-symbolic",
        .options = options,
        .num_options = num_presets,
        .show_cancel = TRUE,        /* 3+选项，垂直列表模式 */
        .timeout_seconds = 10,      /* 10秒超时 */
        .default_button = -1,       /* 超时不选任何选项 = 恢复原尺寸 */
        .on_timeout = on_size_timeout,
        .timeout_data = self,
    };

    wjz_dialog_show(self->dialog, parent, &config);
    g_free(options);
}

/* ── 显示屏幕设置主对话框 ── */
static void on_screen_preset_selected(int button_index, gpointer d) {
    WjzScreenSettings *self = d;
    /* 用户选择了一个屏幕预设，保存到配置 */
    if (button_index >= 0 && button_index < (int)(sizeof(screen_presets) / sizeof(screen_presets[0]))) {
        const WjzScreenPreset *p = &screen_presets[button_index];
        JsonObject *root = load_floating_config(self);
        json_object_set_int_member(root, "screen.default_width", p->width);
        json_object_set_int_member(root, "screen.default_height", p->height);
        json_object_set_boolean_member(root, "screen.floating_default", p->is_floating);
        save_floating_config(self, root);
        json_object_unref(root);

        fprintf(stderr, "[screen-settings] 默认屏幕尺寸已设为: %s (%dx%d)\n",
            p->name, p->width, p->height);
    }
}

void wjz_screen_settings_show_dialog(WjzScreenSettings *self, GtkWindow *parent) {
    g_return_if_fail(WJZ_IS_SCREEN_SETTINGS(self));

    int num_presets = sizeof(screen_presets) / sizeof(screen_presets[0]);

    /* 加载当前配置 */
    JsonObject *root = load_floating_config(self);
    int cur_w = 0, cur_h = 0;
    if (json_object_has_member(root, "screen.default_width"))
        cur_w = json_object_get_int_member(root, "screen.default_width");
    if (json_object_has_member(root, "screen.default_height"))
        cur_h = json_object_get_int_member(root, "screen.default_height");
    json_object_unref(root);

    /* 构建选项 */
    WjzDialogOption *options = g_new0(WjzDialogOption, num_presets);
    for (int i = 0; i < num_presets; i++) {
        char label[128];
        if (screen_presets[i].width > 0) {
            snprintf(label, sizeof(label), "%s  (%dx%d)%s",
                screen_presets[i].name,
                screen_presets[i].width, screen_presets[i].height,
                (screen_presets[i].width == cur_w &&
                 screen_presets[i].height == cur_h) ? " ← 当前" : "");
        } else {
            snprintf(label, sizeof(label), "%s", screen_presets[i].name);
        }
        options[i].label = label;
        options[i].style_class = NULL;
        options[i].callback = on_screen_preset_selected;
        options[i].user_data = self;
    }

    WjzDialogConfig config = {
        .title = "屏幕大小设置",
        .body = "选择默认的窗口/屏幕显示大小\n适用于悬浮窗和 Windows 应用",
        .icon_name = "video-display-symbolic",
        .options = options,
        .num_options = num_presets,
        .show_cancel = TRUE,
        .timeout_seconds = 10,
        .default_button = -1,  /* 超时 = 不变更 */
        .on_timeout = NULL,
        .timeout_data = NULL,
    };

    wjz_dialog_show(self->dialog, parent, &config);
    g_free(options);
}

/* ── 悬浮窗管理 ── */
void wjz_screen_settings_set_window_size(WjzScreenSettings *self,
                                          const char *app_id,
                                          int width, int height) {
    g_return_if_fail(WJZ_IS_SCREEN_SETTINGS(self) && app_id);

    JsonObject *root = load_floating_config(self);

    /* 获取或创建 apps 对象 */
    if (!json_object_has_member(root, "apps"))
        json_object_set_object_member(root, "apps", json_object_new());
    JsonObject *apps = json_object_get_object_member(root, "apps");

    /* 创建或更新应用配置 */
    if (!json_object_has_member(apps, app_id))
        json_object_set_object_member(apps, app_id, json_object_new());
    JsonObject *app_cfg = json_object_get_object_member(apps, app_id);

    json_object_set_int_member(app_cfg, "width", width);
    json_object_set_int_member(app_cfg, "height", height);
    json_object_set_boolean_member(app_cfg, "floating", TRUE);

    save_floating_config(self, root);
    json_object_unref(root);

    fprintf(stderr, "[screen-settings] 设置 %s 窗口大小: %dx%d\n",
        app_id, width, height);
}

/* ── 列出悬浮窗 ── */
GPtrArray *wjz_screen_settings_list_floating_windows(WjzScreenSettings *self) {
    g_return_val_if_fail(WJZ_IS_SCREEN_SETTINGS(self), NULL);

    JsonObject *root = load_floating_config(self);
    GPtrArray *list = g_ptr_array_new_with_free_func(g_free);

    if (json_object_has_member(root, "apps")) {
        JsonObject *apps = json_object_get_object_member(root, "apps");
        GList *members = json_object_get_members(apps);
        for (GList *l = members; l; l = l->next) {
            const char *app_id = l->data;
            JsonObject *cfg = json_object_get_object_member(apps, app_id);
            if (cfg && json_object_get_boolean_member(cfg, "floating")) {
                g_ptr_array_add(list, g_strdup(app_id));
            }
        }
        g_list_free(members);
    }

    json_object_unref(root);
    return list;
}
