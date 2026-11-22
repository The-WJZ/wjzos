#ifndef WJZ_QUICK_SETTINGS_H
#define WJZ_QUICK_SETTINGS_H

#include <gtk/gtk.h>

#define WJZ_TYPE_QUICK_SETTINGS (wjz_quick_settings_get_type())
G_DECLARE_FINAL_TYPE(WjzQuickSettings, wjz_quick_settings, WJZ, QUICK_SETTINGS, GtkWidget)

WjzQuickSettings *wjz_quick_settings_new(void);

#endif