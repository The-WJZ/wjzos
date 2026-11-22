store_sources = files('main.c')

executable('wjz-store', store_sources,
  dependencies: [gtk4, libadwaita, glib, gio],
  install: true,
)

install_data('wjz-store.desktop',
  install_dir: get_option('datadir') / 'applications',
)
