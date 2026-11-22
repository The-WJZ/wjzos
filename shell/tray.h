#ifndef WJZ_TRAY_H
#define WJZ_TRAY_H

#include <gtk/gtk.h>

#define WJZ_TYPE_TRAY (wjz_tray_get_type())
G_DECLARE_FINAL_TYPE(WjzTray, wjz_tray, WJZ, TRAY, GtkWidget)

WjzTray *wjz_tray_new(void);

#endif