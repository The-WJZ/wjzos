/*
 * WJZOS Shell — screen-settings.h
 *
 * 屏幕内屏幕 / 窗口大小设置
 * - 管理悬浮窗 (Windows App、class land 等) 的窗口尺寸
 * - 支持自定义屏幕内屏幕分辨率
 * - 10秒不确认自动恢复原尺寸
 */

#ifndef WJZ_SCREEN_SETTINGS_H
#define WJZ_SCREEN_SETTINGS_H

#include <gtk/gtk.h>

#define WJZ_TYPE_SCREEN_SETTINGS (wjz_screen_settings_get_type())
G_DECLARE_FINAL_TYPE(WjzScreenSettings, wjz_screen_settings, WJZ, SCREEN_SETTINGS, GtkWidget)

/* 窗口尺寸预设 */
typedef struct {
    const char *name;           /* 显示名称 */
    const char *description;    /* 描述 */
    int         width;          /* 宽度 px */
    int         height;         /* 高度 px */
    gboolean    is_floating;    /* 是否悬浮窗模式 */
} WjzScreenPreset;

/* 窗口信息 (用于悬浮窗管理) */
typedef struct {
    char    *app_id;            /* 应用ID */
    char    *title;             /* 窗口标题 */
    int      width;             /* 当前宽度 */
    int      height;            /* 当前高度 */
    int      x;                 /* 位置 X */
    int      y;                 /* 位置 Y */
    gboolean is_floating;       /* 是否悬浮窗 */
    gboolean is_windows_app;    /* 是否 Windows 应用 (Wine) */
    gboolean is_android_app;    /* 是否 Android 应用 (Waydroid) */
} WjzWindowInfo;

/* 回调类型 */
typedef void (*WjzScreenSettingsCallback)(const WjzScreenPreset *preset, gpointer user_data);

/* 创建 */
WjzScreenSettings *wjz_screen_settings_new(void);

/* 显示屏幕设置对话框 */
void wjz_screen_settings_show_dialog(WjzScreenSettings *self, GtkWindow *parent);

/* 显示悬浮窗大小选择器 (带10秒超时) */
void wjz_screen_settings_show_size_picker(WjzScreenSettings *self,
                                           GtkWindow *parent,
                                           const char *app_name,
                                           int current_width,
                                           int current_height,
                                           WjzScreenSettingsCallback callback,
                                           gpointer user_data);

/* 获取当前活跃的悬浮窗列表 */
GPtrArray *wjz_screen_settings_list_floating_windows(WjzScreenSettings *self);

/* 设置应用的窗口尺寸 */
void wjz_screen_settings_set_window_size(WjzScreenSettings *self,
                                          const char *app_id,
                                          int width, int height);

/* 获取预设列表 */
const WjzScreenPreset *wjz_screen_settings_get_presets(int *count);

#endif /* WJZ_SCREEN_SETTINGS_H */
