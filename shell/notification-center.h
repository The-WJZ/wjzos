#ifndef WJZ_NOTIFICATION_CENTER_H
#define WJZ_NOTIFICATION_CENTER_H

#include <gtk/gtk.h>

typedef struct {
    char *app_name, *title, *body, *icon, *time_str;
} WjzNotifEntry;

#define WJZ_TYPE_NOTIFICATION_CENTER (wjz_notification_center_get_type())
G_DECLARE_FINAL_TYPE(WjzNotificationCenter, wjz_notification_center, WJZ, NOTIFICATION_CENTER, GtkWidget)

WjzNotificationCenter *wjz_notification_center_new(void);
void wjz_notification_center_add(WjzNotificationCenter *self, const char *app,
                                  const char *title, const char *body, const char *icon);
void wjz_notification_center_toggle(WjzNotificationCenter *self);

#endif