#ifndef WJZ_LAUNCHER_H
#define WJZ_LAUNCHER_H

#include <gtk/gtk.h>
#include "app-manager.h"

typedef struct AppLauncher AppLauncher;

#define WJZ_TYPE_LAUNCHER (wjz_launcher_get_type())
G_DECLARE_FINAL_TYPE(WjzLauncher, wjz_launcher, WJZ, LAUNCHER, GtkWidget)

WjzLauncher *wjz_launcher_new(WjzAppManager *mgr);
void         wjz_launcher_refresh(WjzLauncher *self);
void         wjz_launcher_set_app_launcher(WjzLauncher *self, AppLauncher *launcher);

#endif