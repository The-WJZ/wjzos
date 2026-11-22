#ifndef WJZ_RECORDING_MONITOR_H
#define WJZ_RECORDING_MONITOR_H
#include <gtk/gtk.h>
#include "capsule.h"
#define WJZ_TYPE_RECORDING_MONITOR (wjz_recording_monitor_get_type())
G_DECLARE_FINAL_TYPE(WjzRecordingMonitor, wjz_recording_monitor, WJZ, RECORDING_MONITOR, GObject)
WjzRecordingMonitor *wjz_recording_monitor_new(WjzCapsule *capsule);
#endif