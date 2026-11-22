winblocker_sources = files('main.c')

executable('wjz-winblocker', winblocker_sources,
  dependencies: [gtk4, libadwaita, glib, gio],
  install: true,
)

install_data('wjz-winblocker.desktop',
  install_dir: get_option('datadir') / 'applications',
)
