#ifndef WJZ_MPRIS_MONITOR_H
#define WJZ_MPRIS_MONITOR_H
#include <gtk/gtk.h>
#include "capsule.h"
#define WJZ_TYPE_MPRIS_MONITOR (wjz_mpris_monitor_get_type())
G_DECLARE_FINAL_TYPE(WjzMprisMonitor, wjz_mpris_monitor, WJZ, MPRIS_MONITOR, GObject)
WjzMprisMonitor *wjz_mpris_monitor_new(WjzCapsule *capsule);
#endif