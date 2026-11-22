settings_sources = files('main.c')

executable('wjz-settings', settings_sources,
  dependencies: [gtk4, libadwaita, glib, gio, json_glib, fontconfig, freetype],
  include_directories: [include_directories('../../libwjz'), include_directories('../../wjzhal')],
  install: true,
)

install_data('wjz-settings.desktop',
  install_dir: get_option('datadir') / 'applications',
)
