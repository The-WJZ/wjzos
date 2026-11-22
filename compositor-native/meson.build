# WJZOS Native Compositor — meson.build
# 完全自研，不依赖 wlroots，直接使用 DRM/GBM/EGL/libinput

wayland_scanner = find_program('wayland-scanner')

wayland_protocols_dir = wayland_protocols.get_variable(pkgconfig: 'pkgdatadir')

# 生成 xdg-shell 协议头
xdg_shell_xml = wayland_protocols_dir / 'stable/xdg-shell/xdg-shell.xml'
xdg_shell_server_h = custom_target('xdg-shell-server-protocol-h',
    input: xdg_shell_xml,
    output: 'xdg-shell-server-protocol.h',
    command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

xdg_shell_server_c = custom_target('xdg-shell-server-protocol-c',
    input: xdg_shell_xml,
    output: 'xdg-shell-server-protocol.c',
    command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# 生成 linux-dmabuf 协议头
dmabuf_xml = wayland_protocols_dir / 'unstable/linux-dmabuf/linux-dmabuf-unstable-v1.xml'
dmabuf_server_h = custom_target('linux-dmabuf-unstable-v1-server-protocol-h',
    input: dmabuf_xml,
    output: 'linux-dmabuf-unstable-v1-server-protocol.h',
    command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

dmabuf_server_c = custom_target('linux-dmabuf-unstable-v1-server-protocol-c',
    input: dmabuf_xml,
    output: 'linux-dmabuf-unstable-v1-server-protocol-c.c',
    command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# 生成 wlr-layer-shell 协议头（如果有 wlr-protocols）
# wlr_layer_xml = wayland_protocols_dir / 'wlr-layer-shell-unstable-v1.xml'
# wlr_layer_server_h = custom_target(...)

comp_src = files(
    'main.c',
    'drm.c',
    'gbm.c',
    'renderer.c',
    'input.c',
    'wm.c',
    'animation.c',
    'protocols/wl-compositor.c',
    'protocols/wl-shm.c',
    'protocols/wl-seat.c',
    'protocols/xdg-shell.c',
    'protocols/subcompositor.c',
    'protocols/dmabuf.c',
    'protocols/layer-shell.c',
)

comp_deps = [
    wayland_server,
    libdrm,
    gbm,
    egl,
    glesv2,
    libinput_dep,
    xkbcommon,
    pixman,
    libudev,
    math,
]

comp_c_args = ['-D_GNU_SOURCE']

executable('wjzos-compositor',
    comp_src,
    xdg_shell_server_h,
    xdg_shell_server_c,
    dmabuf_server_h,
    dmabuf_server_c,
    dependencies: comp_deps,
    c_args: comp_c_args,
    install: true,
    install_dir: get_option('prefix') / 'bin',
)
