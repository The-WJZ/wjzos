#ifndef WJZ_NAV_BAR_H
#define WJZ_NAV_BAR_H

#include <gtk/gtk.h>

#define WJZ_TYPE_NAV_BAR (wjz_nav_bar_get_type())
G_DECLARE_FINAL_TYPE(WjzNavBar, wjz_nav_bar, WJZ, NAV_BAR, GtkWidget)

WjzNavBar *wjz_nav_bar_new(void);

#endif