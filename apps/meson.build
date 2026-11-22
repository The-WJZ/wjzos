# ── WJZOS Apps 构建 ──

# Build system-services as a separate static lib for apps that need svc_*
system_services_lib = static_library('system-services',
  files('../shell/system-services.c'),
  dependencies: [glib, gio, gtk4, json_glib, libwjz_link],
  include_directories: [
    include_directories('../shell'),
    include_directories('../wjzhal'),
    include_directories('../wjzipc'),
    include_directories('../libwjz'),
  ],
  link_with: [wjzhal, wjzipc, libwjz],
)

system_svc_dep = declare_dependency(
  link_with: system_services_lib,
  include_directories: include_directories('../shell'),
)

# ── Apps that use system-services (svc_* + wjz_log_write) ──
subdir('bluetooth')
subdir('network')
subdir('phone')
subdir('messages')
subdir('contacts')
subdir('camera')
subdir('recorder')
subdir('alarm')
subdir('gallery')
subdir('browser')
subdir('calendar')
subdir('screenshot')
subdir('weather')

# ── Apps that don't use system-services ──
subdir('calc')
subdir('files')
subdir('store')
subdir('code-editor')
subdir('file-archiver')
subdir('time-machine')
subdir('scanner')
subdir('iso-builder')

# ── Skipped ──
# subdir('settings')    — libadwaita >= 1.4
# subdir('winblocker')  — libadwaita >= 1.4
# subdir('clock')       — GTK >= 4.12
# subdir('terminal')    — vte-2.91-gtk4
# subdir('calendar')    — wjz_log_write linkage (now solved)
# subdir('screenshot')  — wjz_log_write linkage (now solved)
# subdir('weather')     — wjz_log_write linkage (now solved)
