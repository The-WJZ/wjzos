terminal_sources = files('main.c')

# vte-2.91 ships gtk3 headers; skip terminal if vte-gtk4 not available
vtegtk4 = dependency('vte-2.91-gtk4', required: false)
if vtegtk4.found()
  executable('wjz-terminal', terminal_sources,
    dependencies: [gtk4, libadwaita, glib, gio, vtegtk4],
    install: true,
  )

  install_data('wjz-terminal.desktop',
    install_dir: get_option('datadir') / 'applications',
  )
endif
