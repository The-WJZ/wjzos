libwjz_sources = files(
  'wpk-format.c',
  'wpk-compress.c',
  'wpk-crypto.c',
  'wpk-package-db.c',
  'wpk-runtime.c',
  'wjz-log.c',
)

libwjz_deps = [gtk4, json_glib, glib, gio]
if zlib_dep.found()
  libwjz_deps += zlib_dep
endif
if zstd_dep.found()
  libwjz_deps += zstd_dep
endif
if lzma_dep.found()
  libwjz_deps += lzma_dep
endif

libwjz = static_library('wjz', libwjz_sources,
  dependencies: libwjz_deps,
  include_directories: [include_directories('.'), include_directories('../wjzhal')],
  link_with: wjzhal,
)

libwjz_inc = include_directories('.')
libwjz_link = declare_dependency(
  link_with: libwjz,
  include_directories: libwjz_inc,
)