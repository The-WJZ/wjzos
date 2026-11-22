dl_dep = cc.find_library('dl', required: false)

libwjz_inc = include_directories('../libwjz')

executable('wjzos-init', 'main.c', 'service.c', 'property.c',
  dependencies: [glib, gio, math, dl_dep],
  link_with: libwjz,
  include_directories: libwjz_inc,
  install: true,
  install_dir: '/sbin',
)
