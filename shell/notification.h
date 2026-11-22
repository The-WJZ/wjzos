#ifndef WJZ_NOTIFICATION_H
#define WJZ_NOTIFICATION_H

#include <gtk/gtk.h>

#define WJZ_TYPE_NOTIFY_DAEMON (wjz_notify_daemon_get_type())
G_DECLARE_FINAL_TYPE(WjzNotifyDaemon, wjz_notify_daemon, WJZ, NOTIFY_DAEMON, GtkWidget)

WjzNotifyDaemon *wjz_notify_daemon_new(void);
void wjz_notify_daemon_show(WjzNotifyDaemon *self, const char *title,
                             const char *body, const char *icon);

#endif