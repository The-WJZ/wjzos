iso_builder_sources = files('main.c')
iso_builder_deps = [gtk4, libadwaita, glib]
iso_builder_link = [libwjz]

executable('wjz-iso-builder',
  iso_builder_sources,
  dependencies: iso_builder_deps,
  link_with: iso_builder_link,
  install: true,
  install_dir: get_option('bindir'),
)
