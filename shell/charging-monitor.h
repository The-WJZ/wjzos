#ifndef WJZ_CHARGING_MONITOR_H
#define WJZ_CHARGING_MONITOR_H
#include <gtk/gtk.h>
#include "capsule.h"
#define WJZ_TYPE_CHARGING_MONITOR (wjz_charging_monitor_get_type())
G_DECLARE_FINAL_TYPE(WjzChargingMonitor, wjz_charging_monitor, WJZ, CHARGING_MONITOR, GObject)
WjzChargingMonitor *wjz_charging_monitor_new(WjzCapsule *capsule);
#endif