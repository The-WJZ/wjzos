/*
 * WJZOS 应用启动动画
 *
 * 从图标位置展开为全屏应用的连贯动画。
 * 600ms 内完成，60fps，每一帧都是自绘。
 */
#ifndef WJZOS_APP_LAUNCHER_H
#define WJZOS_APP_LAUNCHER_H

#include <gtk/gtk.h>
#include "app-manager.h"

typedef struct AppLauncher AppLauncher;

AppLauncher *app_launcher_new(GtkWindow *parent, GtkOverlay *overlay);

/* 启动应用 (带动画) */
void app_launcher_launch(AppLauncher *launcher,
                         const WjzAppInfo *info,
                         int icon_x, int icon_y,
                         int icon_w, int icon_h);

/* 关闭应用 (反向动画) */
void app_launcher_close_animation(AppLauncher *launcher,
                                  int icon_x, int icon_y,
                                  int icon_w, int icon_h);

/* 动画是否正在播放 */
bool app_launcher_is_animating(AppLauncher *launcher);

/* 设置动画完成回调 */
void app_launcher_set_on_complete(AppLauncher *launcher,
                                  void (*callback)(gpointer),
                                  gpointer data);

/* 获取 launcher overlay widget (用于添加到窗口) */
GtkWidget *app_launcher_get_widget(AppLauncher *launcher);

#endif
