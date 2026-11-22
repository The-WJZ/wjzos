#ifndef WJZ_PANEL_H
#define WJZ_PANEL_H

#include <gtk/gtk.h>

#define WJZ_TYPE_PANEL (wjz_panel_get_type())
G_DECLARE_FINAL_TYPE(WjzPanel, wjz_panel, WJZ, PANEL, GtkWidget)

WjzPanel *wjz_panel_new(const char *camera_position);
void      wjz_panel_set_camera_position(WjzPanel *self, const char *position);

#endif