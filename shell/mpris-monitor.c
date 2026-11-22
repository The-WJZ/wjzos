/*
 * mpris-monitor.c — 改造版
 * 原: GDBus + MPRIS
 * 改: wjz_ipc_signal_connect(WJZ_SVC_MEDIA, ...)
 */

#include "mpris-monitor.h"
#include "capsule.h"
#include "wjzipc.h"
#include <gtk/gtk.h>
#include <string.h>

struct _WjzMprisMonitor {
    GObject parent;
    WjzCapsule *capsule;
    char active_player[128];
    char title[128];
    char artist[64];
    char album[128];
    bool playing;
    int64_t position_us;
    int64_t duration_us;
};

G_DEFINE_TYPE(WjzMprisMonitor, wjz_mpris_monitor, G_TYPE_OBJECT)

/* 原: g_dbus_connection_call(bus, name, "/org/mpris/MediaPlayer2",
 *       "org.mpris.MediaPlayer2.Player", "PlayPause", ...)
 * 改: wjz_ipc_call(WJZ_SVC_MEDIA, METHOD_PLAY_PAUSE, ...) */

void wjz_mpris_monitor_play_pause(WjzMprisMonitor *m) {
    wjz_ipc_msg_t *msg = wjz_ipc_msg_new(WJZ_IPC_METHOD_CALL, WJZ_SVC_MEDIA, 1);
    wjz_ipc_msg_t *reply = NULL;
    if (wjz_ipc_call(WJZ_SVC_MEDIA, 1, msg, &reply) == 0) {
        wjz_ipc_msg_free(reply);
    }
    wjz_ipc_msg_free(msg);
}

void wjz_mpris_monitor_next(WjzMprisMonitor *m) {
    wjz_ipc_msg_t *msg = wjz_ipc_msg_new(WJZ_IPC_METHOD_CALL, WJZ_SVC_MEDIA, 2);
    wjz_ipc_msg_t *reply = NULL;
    if (wjz_ipc_call(WJZ_SVC_MEDIA, 2, msg, &reply) == 0) {
        wjz_ipc_msg_free(reply);
    }
    wjz_ipc_msg_free(msg);
}

void wjz_mpris_monitor_prev(WjzMprisMonitor *m) {
    wjz_ipc_msg_t *msg = wjz_ipc_msg_new(WJZ_IPC_METHOD_CALL, WJZ_SVC_MEDIA, 3);
    wjz_ipc_msg_t *reply = NULL;
    if (wjz_ipc_call(WJZ_SVC_MEDIA, 3, msg, &reply) == 0) {
        wjz_ipc_msg_free(reply);
    }
    wjz_ipc_msg_free(msg);
}

/* 原: g_bus_watch_name_on_connection(bus, "org.mpris.MediaPlayer2.*", on_appear, on_vanish, ...)
 * 改: wjz_ipc_signal_connect(WJZ_SVC_MEDIA, ...) */

static void on_media_changed(const wjz_ipc_msg_t *msg, void *ud) {
    WjzMprisMonitor *m = ud;

    const char *title = wjz_ipc_msg_get_string(msg, 0);
    const char *artist = wjz_ipc_msg_get_string(msg, 1);
    const char *album = wjz_ipc_msg_get_string(msg, 2);
    int playing = wjz_ipc_msg_get_int32(msg, 3);

    if (title) strncpy(m->title, title, sizeof(m->title) - 1);
    if (artist) strncpy(m->artist, artist, sizeof(m->artist) - 1);
    if (album) strncpy(m->album, album, sizeof(m->album) - 1);
    m->playing = playing;

    g_signal_emit_by_name(m, "changed");
}

static void wjz_mpris_monitor_init(WjzMprisMonitor *m) {
    /* 订阅媒体信号 (替代 D-Bus watch) */
    wjz_ipc_signal_connect(WJZ_SVC_MEDIA, 0 /* STATE_CHANGED */,
                           on_media_changed, m);
}

const char* wjz_mpris_monitor_get_title(WjzMprisMonitor *m) { return m->title; }
const char* wjz_mpris_monitor_get_artist(WjzMprisMonitor *m) { return m->artist; }
bool wjz_mpris_monitor_is_playing(WjzMprisMonitor *m) { return m->playing; }

WjzMprisMonitor *wjz_mpris_monitor_new(WjzCapsule *capsule) {
    WjzMprisMonitor *m = g_object_new(WJZ_TYPE_MPRIS_MONITOR, NULL);
    m->capsule = capsule;
    return m;
}

static void wjz_mpris_monitor_class_init(WjzMprisMonitorClass *klass) {
    (void)klass;
}
