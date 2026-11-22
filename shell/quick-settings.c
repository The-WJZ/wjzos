#include "quick-settings.h"
#include "wjzhal.h"
#include <gtk/gtk.h>

struct _WjzQuickSettings {
    GtkWidget parent;
};

G_DEFINE_TYPE(WjzQuickSettings, wjz_quick_settings, GTK_TYPE_WIDGET)

static void wjz_quick_settings_init(WjzQuickSettings *self) {}

static void wjz_quick_settings_class_init(WjzQuickSettingsClass *klass) {}

WjzQuickSettings *wjz_quick_settings_new(void) {
    return g_object_new(WJZ_TYPE_QUICK_SETTINGS, NULL);
}
