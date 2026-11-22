zstd_dep = dependency('libzstd', required: false)
zlib_dep = dependency('zlib', required: true)

deps = [zlib_dep]
wjzhal_args = []
if zstd_dep.found()
  deps += zstd_dep
  wjzhal_args += '-DHAVE_ZSTD=1'
endif

wjzhal = static_library('wjzhal',
  'wjzhal_linux.c',
  dependencies: deps,
  c_args: wjzhal_args,
  install: true,
)

install_headers('wjzhal.h')

pkg = import('pkgconfig')
pkg.generate(wjzhal,
  name: 'wjzhal',
  description: 'WJZOS Hardware Abstraction Layer',
  version: '0.1.3',
)
