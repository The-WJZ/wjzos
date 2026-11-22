project('wjzos', 'c',
  version: '0.1.3',
  license: 'MIT',
  default_options: [
    'c_std=c17',
    'warning_level=2',
    'buildtype=release',
    'prefix=/usr',
  ],
)

cc = meson.get_compiler('c')

# ── Shell / App 依赖 ──
gtk4       = dependency('gtk4', version: '>= 4.6', required: false)
libadwaita = dependency('libadwaita-1', version: '>= 1.1', required: false)
json_glib  = dependency('json-glib-1.0', required: false)
gio        = dependency('gio-2.0', required: false)
glib       = dependency('glib-2.0', required: false)
vte        = dependency('vte-2.91', required: false)

# ── 合成器 / 渲染依赖 ──
egl        = dependency('egl', required: true)
glesv2     = dependency('glesv2', required: true)
libdrm     = dependency('libdrm', required: true)
gbm        = dependency('gbm', required: true)
cairo      = dependency('cairo', required: true)
fontconfig = dependency('fontconfig', required: true)
freetype   = dependency('freetype2', required: true)
libpng     = dependency('libpng', required: true)

# ── 合成器专用依赖（native compositor）──
wayland_server = dependency('wayland-server', required: true)
xkbcommon      = dependency('xkbcommon', required: true)
pixman         = dependency('pixman-1', required: true)
libudev        = dependency('libudev', required: true)
libinput_dep   = dependency('libinput', required: true)
wayland_protocols = dependency('wayland-protocols', required: true)

zstd_dep = dependency('libzstd', required: false)
if zstd_dep.found()
  add_project_arguments('-DHAVE_ZSTD=1', language: 'c')
endif

lzma_dep = dependency('liblzma', required: false)
if lzma_dep.found()
  add_project_arguments('-DHAVE_LZMA=1', language: 'c')
endif

zlib_dep = dependency('zlib', required: false)

math = cc.find_library('m', required: true)

# GLib 2.74+ compat
if not cc.has_header_symbol('glib.h', 'G_APPLICATION_DEFAULT_FLAGS', dependencies: glib)
  add_project_arguments('-DG_APPLICATION_DEFAULT_FLAGS=G_APPLICATION_FLAGS_NONE', language: 'c')
endif

# ── 子目录（仅当目录存在时才构建）──

# ═══════════════════════════════════════════════════════════════
#  去 Linux 化模块 (WJZOS v2) — 需先于 libwjz 构建
# ═══════════════════════════════════════════════════════════════

# HAL 硬件抽象层 (替代所有 /sys/ 和 system() 调用)
if run_command('test', '-d', meson.project_source_root() / 'wjzhal', check: false).returncode() == 0
  subdir('wjzhal')
endif

# 自研 IPC (替代 D-Bus)
if run_command('test', '-d', meson.project_source_root() / 'wjzipc', check: false).returncode() == 0
  subdir('wjzipc')
endif

# 微内核 (替代 Linux 内核，目标 < 128MB 启动内存)
if run_command('test', '-d', meson.project_source_root() / 'WJZKernel', check: false).returncode() == 0
  subdir('WJZKernel')
endif

# Linux 兼容层 (让 Linux ELF 在 WJZKernel 上运行)
if run_command('test', '-d', meson.project_source_root() / 'linux-compat', check: false).returncode() == 0
  subdir('linux-compat')
endif

if run_command('test', '-d', meson.project_source_root() / 'libwjz', check: false).returncode() == 0
  subdir('libwjz')
endif

if run_command('test', '-d', meson.project_source_root() / 'wpk', check: false).returncode() == 0
  subdir('wpk')
endif

if run_command('test', '-d', meson.project_source_root() / 'init', check: false).returncode() == 0
  subdir('init')
endif

# 自研合成器（compositor-native）：不依赖 wlroots，直接使用 DRM/GBM/EGL
# 通过 meson configure -Dnative_compositor=true 启用
if get_option('native_compositor')
  subdir('compositor-native')
else
  # 基于 wlroots 的合成器（需要 wlroots-0.18）
  if run_command('test', '-d', meson.project_source_root() / 'compositor', check: false).returncode() == 0
    subdir('compositor')
  endif
endif

if run_command('test', '-d', meson.project_source_root() / 'shell', check: false).returncode() == 0
  subdir('shell')
endif

if run_command('test', '-d', meson.project_source_root() / 'apps', check: false).returncode() == 0
  subdir('apps')
endif
