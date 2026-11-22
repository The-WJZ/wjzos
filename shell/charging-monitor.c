/*
 * charging-monitor.c — 改造版
 *
 * 原代码: fopen("/sys/class/power_supply/BAT0/capacity")
 *         fopen("/sys/class/power_supply/BAT0/status")
 * 改造:   wjz_hal_battery_pct() / wjz_hal_battery_charging()
 */

#include "charging-monitor.h"
#include "wjzhal.h"
#include <gtk/gtk.h>

struct _WjzChargingMonitor {
    GObject parent;
    int percentage;
    gboolean charging;
    guint timer_id;
};

G_DEFINE_TYPE(WjzChargingMonitor, wjz_charging_monitor, G_TYPE_OBJECT)

enum {
    PROP_0,
    PROP_PERCENTAGE,
    PROP_CHARGING,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

static void wjz_charging_monitor_get_property(GObject *object, guint prop_id, GValue *value, GParamSpec *pspec) {
    WjzChargingMonitor *self = WJZ_CHARGING_MONITOR(object);
    switch (prop_id) {
    case PROP_PERCENTAGE: g_value_set_int(value, self->percentage); break;
    case PROP_CHARGING: g_value_set_boolean(value, self->charging); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec); break;
    }
}

static void wjz_charging_monitor_set_property(GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec) {
    (void)object; (void)value; (void)pspec; (void)prop_id;
}

/* 原代码:
 * static int read_pct(void) {
 *     FILE *f = fopen("/sys/class/power_supply/BAT0/capacity","r");
 *     if(!f) return -1; int p=-1; fscanf(f,"%d",&p); fclose(f); return p;
 * }
 */
static void update_battery(WjzChargingMonitor *self) {
    /* 改造: 使用 HAL API 替代 /sys/ 读取 */
    int new_pct = wjz_hal_battery_pct();
    gboolean new_charging = wjz_hal_battery_charging();

    gboolean changed = FALSE;

    if (new_pct != self->percentage) {
        self->percentage = new_pct;
        g_object_notify_by_pspec(G_OBJECT(self), props[PROP_PERCENTAGE]);
        changed = TRUE;
    }

    if (new_charging != self->charging) {
        self->charging = new_charging;
        g_object_notify_by_pspec(G_OBJECT(self), props[PROP_CHARGING]);
        changed = TRUE;
    }

    if (changed) {
        g_signal_emit_by_name(self, "changed");
    }
}

static gboolean on_timer(gpointer data) {
    WjzChargingMonitor *self = data;
    update_battery(self);
    return G_SOURCE_CONTINUE;
}

static void wjz_charging_monitor_init(WjzChargingMonitor *self) {
    self->percentage = -1;
    self->charging = FALSE;

    /* 首次读取 */
    update_battery(self);

    /* 每 30 秒轮询 */
    self->timer_id = g_timeout_add_seconds(30, on_timer, self);
}

static void wjz_charging_monitor_class_init(WjzChargingMonitorClass *klass) {
    GObjectClass *object_class = G_OBJECT_CLASS(klass);
    object_class->get_property = wjz_charging_monitor_get_property;
    object_class->set_property = wjz_charging_monitor_set_property;

    props[PROP_PERCENTAGE] = g_param_spec_int("percentage", NULL, NULL, -1, 100, -1, G_PARAM_READABLE);
    props[PROP_CHARGING] = g_param_spec_boolean("charging", NULL, NULL, FALSE, G_PARAM_READABLE);
    g_object_class_install_properties(object_class, N_PROPS, props);

    g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

int wjz_charging_monitor_get_percentage(WjzChargingMonitor *self) {
    g_return_val_if_fail(WJZ_IS_CHARGING_MONITOR(self), -1);
    return self->percentage;
}

gboolean wjz_charging_monitor_is_charging(WjzChargingMonitor *self) {
    g_return_val_if_fail(WJZ_IS_CHARGING_MONITOR(self), FALSE);
    return self->charging;
}

WjzChargingMonitor *wjz_charging_monitor_new(WjzCapsule *capsule) {
    (void)capsule;
    return g_object_new(WJZ_TYPE_CHARGING_MONITOR, NULL);
}
