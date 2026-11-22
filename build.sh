#!/bin/bash
# WJZOS 快速构建脚本
# 使用 gcc 直接编译，不依赖 meson
# 用法: ./build.sh [clean|all|shell|apps|init|wpk]

set -e
cd "$(dirname "$0")"

BUILD_DIR="build-gcc"
PREFIX="${PREFIX:-/usr}"
CC="${CC:-gcc}"
CFLAGS="-std=c17 -O2 -Wall -Wno-unused-variable -Wno-unused-function -Wno-unused-but-set-variable -Wno-format -I. -Ishell -Ilibwjz -Iicos"
LDFLAGS="-lm -lpthread"

# 依赖检测
pkg_config() {
    pkg-config --cflags --libs "$@" 2>/dev/null || echo ""
}

GTK4_FLAGS=$(pkg_config gtk4 libadwaita-1 json-glib-1.0 glib-2.0 gio-2.0)
WAYLAND_FLAGS=$(pkg_config wayland-server xkbcommon pixman-1 libinput libudev)
RENDER_FLAGS=$(pkg_config egl glesv2 libdrm gbm cairo fontconfig freetype2 libpng)
VTE_FLAGS=$(pkg_config vte-2.91)
ZSTD_FLAGS=$(pkg_config libzstd)
ZLIB_FLAGS=$(pkg_config zlib)

ALL_CFLAGS="$CFLAGS $GTK4_FLAGS $WAYLAND_FLAGS $RENDER_FLAGS $VTE_FLAGS $ZSTD_FLAGS $ZLIB_FLAGS"
ALL_LDFLAGS="$LDFLAGS $GTK4_FLAGS $WAYLAND_FLAGS $RENDER_FLAGS $VTE_FLAGS $ZSTD_FLAGS $ZLIB_FLAGS"

# ═══════════════════════════════════════════════════════════════
#  内核构建 (wjzkernel)
# ═══════════════════════════════════════════════════════════════

build_kernel() {
    echo "═══ 构建 wjzkernel 微内核 ═══"
    if [ ! -d "wjzkernel" ]; then
        echo "  ⚠ wjzkernel 目录不存在，跳过内核构建"
        return
    fi
    cd wjzkernel
    if command -v nasm &>/dev/null && command -v gcc &>/dev/null; then
        make clean 2>/dev/null || true
        make -j$(nproc) 2>&1
        echo "  ✓ wjzkernel 构建完成"
    else
        echo "  ⚠ 缺少 nasm 或 gcc，跳过内核构建"
    fi
    cd ..
}

build_initrd() {
    echo "═══ 构建 initrd ═══"
    if [ -f "wjzkernel/build-initrd.sh" ]; then
        mkdir -p build
        bash wjzkernel/build-initrd.sh build/initrd.img 2>&1
        echo "  ✓ initrd 构建完成"
    else
        echo "  ⚠ build-initrd.sh 不存在，跳过"
    fi
}

# ═══════════════════════════════════════════════════════════════
#  工具函数
# ═══════════════════════════════════════════════════════════════

compile_obj() {
    local src="$1"
    local obj="$BUILD_DIR/$(echo "$src" | sed 's/[\/\.]/_/g').o"
    if [ ! -f "$obj" ] || [ "$src" -nt "$obj" ]; then
        echo "  CC $src"
        $CC $ALL_CFLAGS -c -o "$obj" "$src" 2>&1 || true
    fi
    echo "$obj"
}

link_exe() {
    local name="$1"
    shift
    local objs="$@"
    echo "  LD $name"
    $CC -o "$BUILD_DIR/$name" $objs $ALL_LDFLAGS 2>&1 || true
}

# ═══════════════════════════════════════════════════════════════
#  构建目标
# ═══════════════════════════════════════════════════════════════

build_libwjz() {
    echo "═══ 构建 libwjz ═══"
    local objs=""
    for src in libwjz/*.c; do
        objs="$objs $(compile_obj "$src")"
    done
    echo "$objs"
}

build_wjzhal() {
    echo "═══ 构建 wjzhal ═══"
    compile_obj "wjzhal/wjzhal_linux.c"
}

build_wjzipc() {
    echo "═══ 构建 wjzipc ═══"
    compile_obj "wjzipc/wjzipc.c"
}

build_shell() {
    echo "═══ 构建 Shell ═══"
    local objs=""
    # Shell 核心
    for src in shell/*.c; do
        objs="$objs $(compile_obj "$src")"
    done
    # Shell 扩展模块
    for dir in device-adapt multi-device audio sandbox ime rotation power-mgmt \
               crash-recovery ota accessibility bluetooth-backend vpn \
               clipboard-sys file-index print i18n theme parental health-sync widgets; do
        if [ -d "shell/$dir" ]; then
            for src in shell/$dir/*.c; do
                [ -f "$src" ] && objs="$objs $(compile_obj "$src")"
            done
        fi
    done
    # 图标
    objs="$objs $(compile_obj "icos/wjz-icons.c")"
    echo "$objs"
}

build_init() {
    echo "═══ 构建 Init ═══"
    local objs=""
    for src in init/*.c; do
        objs="$objs $(compile_obj "$src")"
    done
    echo "$objs"
}

build_wpk() {
    echo "═══ 构建 WPK ═══"
    compile_obj "wpk/main.c"
}

build_app() {
    local name="$1"
    echo "  APP $name"
    compile_obj "apps/$name/main.c"
}

build_apps() {
    echo "═══ 构建应用 ═══"
    local objs=""
    for dir in apps/*/; do
        local name=$(basename "$dir")
        if [ -f "$dir/main.c" ]; then
            objs="$objs $(build_app "$name")"
        fi
    done
    echo "$objs"
}

# ═══════════════════════════════════════════════════════════════
#  主流程
# ═══════════════════════════════════════════════════════════════

do_clean() {
    echo "清理构建目录..."
    rm -rf "$BUILD_DIR"
}

do_all() {
    mkdir -p "$BUILD_DIR"

    echo ""
    echo "╔═══════════════════════════════════════╗"
    echo "║         WJZOS 构建系统                ║"
    echo "║         v0.1.3 - 快速构建             ║"
    echo "╚═══════════════════════════════════════╝"
    echo ""

    # 检测依赖
    echo "检测依赖..."
    for dep in gtk4 libadwaita-1 json-glib-1.0 wayland-server egl glesv2 libdrm gbm cairo; do
        if pkg-config --exists "$dep" 2>/dev/null; then
            echo "  ✓ $dep"
        else
            echo "  ✗ $dep (缺失)"
        fi
    done
    echo ""

    # 编译核心库
    LIBWJZ_OBJS=$(build_libwjz)
    WJZHAL_OBJ=$(build_wjzhal)
    WJZIPC_OBJ=$(build_wjzipc)

    # 编译 Shell
    SHELL_OBJS=$(build_shell)

    # 编译 Init
    INIT_OBJS=$(build_init)

    # 编译 WPK
    WPK_OBJ=$(build_wpk)

    # 编译应用
    APP_OBJS=$(build_apps)

    # 链接
    echo ""
    echo "═══ 链接 ═══"

    link_exe "wjzos-shell" $SHELL_OBJS $LIBWJZ_OBJS $WJZHAL_OBJ $WJZIPC_OBJ
    link_exe "wjzos-init" $INIT_OBJS $LIBWJZ_OBJS
    link_exe "wpk" $WPK_OBJ $LIBWJZ_OBJS

    # 每个应用单独链接
    for dir in apps/*/; do
        local name=$(basename "$dir")
        if [ -f "$dir/main.c" ]; then
            local app_obj="$BUILD_DIR/$(echo "apps/$name/main.c" | sed 's/[\/\.]/_/g').o"
            if [ -f "$app_obj" ]; then
                link_exe "wjz-$name" $app_obj $LIBWJZ_OBJS $WJZHAL_OBJ $WJZIPC_OBJS
            fi
        fi
    done

    echo ""
    echo "═══ 构建内核 ═══"
    build_kernel
    build_initrd

    echo ""
    echo "═══ 构建完成 ═══"
    echo "输出目录: $BUILD_DIR/"
    ls -la "$BUILD_DIR/"* 2>/dev/null | grep -v '\.o$' || true
    echo ""
    if [ -f "wjzkernel/wjzkernel.bin" ]; then
        echo "内核: wjzkernel/wjzkernel.bin"
    fi
    if [ -f "build/initrd.img" ]; then
        echo "initrd: build/initrd.img"
    fi
}

# ═══════════════════════════════════════════════════════════════
#  入口
# ═══════════════════════════════════════════════════════════════

case "${1:-all}" in
    clean) do_clean ;;
    all)   do_all ;;
    shell) mkdir -p "$BUILD_DIR"; SHELL_OBJS=$(build_shell); LIBWJZ_OBJS=$(build_libwjz); WJZHAL_OBJ=$(build_wjzhal); WJZIPC_OBJ=$(build_wjzipc); link_exe "wjzos-shell" $SHELL_OBJS $LIBWJZ_OBJS $WJZHAL_OBJ $WJZIPC_OBJ ;;
    init)  mkdir -p "$BUILD_DIR"; INIT_OBJS=$(build_init); LIBWJZ_OBJS=$(build_libwjz); link_exe "wjzos-init" $INIT_OBJS $LIBWJZ_OBJS ;;
    wpk)   mkdir -p "$BUILD_DIR"; WPK_OBJ=$(build_wpk); LIBWJZ_OBJS=$(build_libwjz); link_exe "wpk" $WPK_OBJ $LIBWJZ_OBJS ;;
    apps)  mkdir -p "$BUILD_DIR"; APP_OBJS=$(build_apps); LIBWJZ_OBJS=$(build_libwjz); WJZHAL_OBJ=$(build_wjzhal) ;;
    kernel) build_kernel ;;
    initrd) build_initrd ;;
    iso)   build_kernel; build_initrd; cd wjzkernel && make iso && cd .. ;;
    run)   build_kernel; build_initrd; cd wjzkernel && make run && cd .. ;;
    # ── 多格式构建 ──
    docker|qcow2|vmdk|ova|img|rpm|deb|flatpak|android-img|html|formats)
        if [[ "$1" == "formats" ]]; then
            bash build-formats.sh all
        else
            bash build-formats.sh "$1"
        fi
        ;;
    *)
        echo "WJZOS 构建系统 v0.1.3"
        echo ""
        echo "用法: $0 <目标>"
        echo ""
        echo "核心构建:"
        echo "  all       构建全部 (用户空间 + 内核 + initrd)"
        echo "  shell     构建桌面 Shell"
        echo "  init      构建 PID 1 初始化系统"
        echo "  wpk       构建包管理器"
        echo "  apps      构建 23 个内置应用"
        echo "  clean     清理构建目录"
        echo ""
        echo "内核构建:"
        echo "  kernel    构建 wjzkernel 微内核"
        echo "  initrd    构建 initrd"
        echo "  iso       构建可启动 ISO"
        echo "  run       QEMU 启动"
        echo ""
        echo "多格式构建 (build-formats.sh):"
        echo "  docker       Docker 容器镜像         (CI/CD、服务器部署)"
        echo "  qcow2        QEMU/KVM 虚拟机磁盘    (Proxmox、OpenStack)"
        echo "  vmdk         VMware 虚拟机磁盘      (VMware Workstation/ESXi)"
        echo "  ova          VirtualBox/VMware 通用  (VirtualBox 导入)"
        echo "  img          USB 原始磁盘镜像       (dd 到 U 盘启动)"
        echo "  rpm          RPM 软件包             (Fedora/RHEL/CentOS)"
        echo "  deb          DEB 软件包             (Debian/Ubuntu)"
        echo "  flatpak      Flatpak 通用包         (所有 Linux 发行版)"
        echo "  android-img  Android 刷机包         (手机线刷)"
        echo "  html         Web 演示页面           (浏览器预览/文档)"
        echo "  formats      构建所有格式"
        ;;
esac
