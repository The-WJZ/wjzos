code_editor_sources = files('main.c')

executable('wjz-code-editor', code_editor_sources,
  dependencies: [gtk4, libadwaita, glib, gio],
  install: true,
)

install_data('wjz-code-editor.desktop',
  install_dir: get_option('datadir') / 'applications',
)
