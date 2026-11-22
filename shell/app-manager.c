/*
 * app-manager.c — 改造版
 * 原: system("am start ...") / system("pm install ...") / system("waydroid ...")
 * 改: wjz_hal_app_launch() / wjz_hal_app_install() / wjz_hal_exec()
 */
#include "app-manager.h"
#include "wjzhal.h"
#include <gtk/gtk.h>
#include <string.h>
#include <stdio.h>

struct _WjzAppManager { GObject parent_instance; };

G_DEFINE_TYPE(WjzAppManager, wjz_app_manager, G_TYPE_OBJECT)

static void wjz_app_manager_class_init(WjzAppManagerClass *c) { (void)c; }
static void wjz_app_manager_init(WjzAppManager *self) { (void)self; }

WjzAppManager *wjz_app_manager_new(void) { return g_object_new(WJZ_TYPE_APP_MANAGER, NULL); }

GPtrArray *wjz_app_manager_list_all(WjzAppManager *self) {
    (void)self;
    return g_ptr_array_new();
}

void wjz_app_manager_launch(WjzAppManager *self, const WjzAppInfo *info) {
    (void)self;
    if (!info) return;
    if (info->exec_cmd) wjz_hal_app_launch(info->exec_cmd);
}

void wjz_app_manager_refresh(WjzAppManager *self) { (void)self; }

const char *wjz_app_type_str(WjzAppType type) {
    switch (type) {
        case WJZ_APP_NATIVE:  return "native";
        case WJZ_APP_ANDROID: return "android";
        case WJZ_APP_WINDOWS: return "windows";
        default: return "unknown";
    }
}
