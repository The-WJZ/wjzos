# WJZOS Compositor — meson.build
#
# Dependencies: wlroots-0.18, wayland-server, xkbcommon, json-glib, pixman, gbm, drm, libinput

wlroots_dep   = dependency('wlroots-0.18', version: '>= 0.18.0',
                    fallback: ['wlroots', 'wlroots_dep'],
                    required: true)
wayland_server = dependency('wayland-server', version: '>= 1.22')
wayland_protos = dependency('wayland-protocols', version: '>= 1.32')
xkbcommon      = dependency('xkbcommon', version: '>= 1.4')
pixman         = dependency('pixman-1')
libinput       = dependency('libinput', version: '>= 1.22')
libdrm         = dependency('libdrm', version: '>= 2.4.118')
gbm            = dependency('gbm')
egl            = dependency('egl')
glesv2         = dependency('glesv2')
json_glib      = dependency('json-glib-1.0')
math           = cc.find_library('m', required: true)

compositor_sources = files(
    'main.c',
    'server.c',
    'output.c',
    'input.c',
    'toplevel.c',
    'layer_shell.c',
    'gesture.c',
)

compositor_deps = [
    wlroots_dep,
    wayland_server,
    wayland_protos,
    xkbcommon,
    pixman,
    libinput,
    libdrm,
    gbm,
    egl,
    glesv2,
    json_glib,
    math,
]

executable('wjzos-compositor',
    compositor_sources,
    dependencies: compositor_deps,
    install: true,
    install_dir: get_option('bindir'),
)
