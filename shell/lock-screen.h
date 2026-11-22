#ifndef WJZ_LOCK_SCREEN_H
#define WJZ_LOCK_SCREEN_H

#include <gtk/gtk.h>

#define WJZ_TYPE_LOCK_SCREEN (wjz_lock_screen_get_type())
G_DECLARE_FINAL_TYPE(WjzLockScreen, wjz_lock_screen, WJZ, LOCK_SCREEN, GtkWidget)

WjzLockScreen *wjz_lock_screen_new(void);
void wjz_lock_screen_lock(WjzLockScreen *self);

#endif