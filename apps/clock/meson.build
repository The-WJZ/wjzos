clock_sources = files('main.c')

executable('wjz-clock', clock_sources,
  dependencies: [gtk4, libadwaita, glib, gio, math],
  install: true,
)

install_data('wjz-clock.desktop',
  install_dir: get_option('datadir') / 'applications',
)
