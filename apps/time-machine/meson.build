time_machine_sources = files('main.c')

executable('wjz-time-machine', time_machine_sources,
  dependencies: [gtk4, libadwaita, glib, gio],
  install: true,
)

install_data('wjz-time-machine.desktop',
  install_dir: get_option('datadir') / 'applications',
)
