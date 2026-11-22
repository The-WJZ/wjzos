/*
 * recording-monitor.c — 改造版
 * 原: system("pgrep -x wf-recorder > /dev/null 2>&1")
 * 改: wjz_hal_process_find("wf-recorder")
 */
#include "recording-monitor.h"
#include "wjzhal.h"
#include <gtk/gtk.h>

struct _WjzRecordingMonitor { GObject parent; gboolean active; guint timer_id; };
G_DEFINE_TYPE(WjzRecordingMonitor, wjz_recording_monitor, G_TYPE_OBJECT)

static gboolean check_recording(gpointer d) {
    WjzRecordingMonitor *m = d;
    gboolean now = wjz_hal_process_find("wf-recorder") ||   /* 原: system("pgrep -x wf-recorder") */
                   wjz_hal_process_find("ffmpeg");
    if (now != m->active) { m->active = now; g_signal_emit_by_name(m, "changed"); }
    return G_SOURCE_CONTINUE;
}

static void wjz_recording_monitor_init(WjzRecordingMonitor *m) {
    m->active = FALSE;
    check_recording(m);
    m->timer_id = g_timeout_add_seconds(2, check_recording, m);
}
gboolean wjz_recording_monitor_is_active(WjzRecordingMonitor *m) { return m->active; }

static void wjz_recording_monitor_class_init(WjzRecordingMonitorClass *klass) {
    (void)klass;
}

WjzRecordingMonitor *wjz_recording_monitor_new(WjzCapsule *capsule) {
    (void)capsule;
    return g_object_new(WJZ_TYPE_RECORDING_MONITOR, NULL);
}
