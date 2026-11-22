threads = dependency('threads')

wjzipc = static_library('wjzipc',
  'wjzipc.c',
  dependencies: [threads],
  install: true,
)

install_headers('wjzipc.h')

pkg = import('pkgconfig')
pkg.generate(wjzipc,
  name: 'wjzipc',
  description: 'WJZOS Lightweight IPC',
  version: '0.1.3',
)
