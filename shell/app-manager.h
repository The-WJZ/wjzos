#ifndef WJZ_APP_MANAGER_H
#define WJZ_APP_MANAGER_H

#include <gtk/gtk.h>

typedef enum {
    WJZ_APP_NATIVE  = 0,
    WJZ_APP_ANDROID = 1,
    WJZ_APP_WINDOWS = 2,
} WjzAppType;

typedef struct {
    char       *name;
    char       *display_name;
    char       *icon_name;
    char       *exec_cmd;
    char       *desktop_file;
    WjzAppType  type;
} WjzAppInfo;

#define WJZ_TYPE_APP_MANAGER (wjz_app_manager_get_type())
G_DECLARE_FINAL_TYPE(WjzAppManager, wjz_app_manager, WJZ, APP_MANAGER, GObject)

WjzAppManager *wjz_app_manager_new(void);
GPtrArray     *wjz_app_manager_list_all(WjzAppManager *self);
void           wjz_app_manager_launch(WjzAppManager *self, const WjzAppInfo *info);
void           wjz_app_manager_refresh(WjzAppManager *self);
const char    *wjz_app_type_str(WjzAppType type);

#endif