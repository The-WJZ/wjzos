files_sources = files('main.c')

executable('wjz-files', files_sources,
  dependencies: [gtk4, libadwaita, glib, gio],
  install: true,
)

install_data('wjz-files.desktop',
  install_dir: get_option('datadir') / 'applications',
)
