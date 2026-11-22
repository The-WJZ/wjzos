calc_sources = files('main.c')

executable('wjz-calc', calc_sources,
  dependencies: [gtk4, libadwaita, glib, gio],
  install: true,
)

install_data('wjz-calc.desktop',
  install_dir: get_option('datadir') / 'applications',
)
