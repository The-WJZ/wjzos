subdir('boot-animation')

shell_sources = files(
  'main.c',
  'panel.c',
  'launcher.c',
  'nav-bar.c',
  'quick-settings.c',
  'notification.c',
  'notification-center.c',
  'lock-screen.c',
  'app-manager.c',
  'tray.c',
  'capsule.c',
  'mpris-monitor.c',
  'charging-monitor.c',
  'recording-monitor.c',
  'dialog.c',
  'screen-settings.c',
  'app-launcher.c',
  'search-overlay.c',
  'ai-backend.c',
  'system-services.c',
)

executable('wjzos-shell', shell_sources,
  dependencies: [gtk4, libadwaita, json_glib, glib, gio, libwjz_link, math, wayland_server],
  include_directories: [include_directories('../wjzhal'), include_directories('../wjzipc'), include_directories('../libwjz')],
  link_with: [wjzhal, wjzipc],
  install: true,
)