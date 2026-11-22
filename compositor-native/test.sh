#!/bin/bash
# WJZOS Native Compositor — test.sh
# 在 QEMU 中测试自研合成器
#
# 用法:
#   ./test.sh build    — 编译合成器
#   ./test.sh run      — 在 QEMU 中运行
#   ./test.sh nested   — 在当前 Wayland 中嵌套运行
#   ./test.sh headless — 无头模式测试

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build"
TEST_DIR="$SCRIPT_DIR/test-rootfs"

# ── 颜色 ──
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m'

log() { echo -e "${GREEN}[test]${NC} $1"; }
warn() { echo -e "${YELLOW}[test]${NC} $1"; }
err() { echo -e "${RED}[test]${NC} $1"; }

# ── 编译 ──
cmd_build() {
    log "编译 wjzos-compositor-native..."

    if ! command -v meson &>/dev/null; then
        err "需要: meson, ninja, wayland-protocols, libwayland-dev, libdrm-dev, libgbm-dev, libinput-dev, libegl-dev, libgles-dev, libxkbcommon-dev"
        err "安装: apt install meson ninja-build wayland-protocols libwayland-dev libdrm-dev libgbm-dev libinput-dev libegl-dev libgles-dev libxkbcommon-dev libudev-dev"
        exit 1
    fi

    cd "$SCRIPT_DIR"
    meson setup "$BUILD_DIR" --wipe 2>/dev/null || meson setup "$BUILD_DIR"
    ninja -C "$BUILD_DIR"

    log "编译完成: $BUILD_DIR/wjzos-compositor-native"
}

# ── 嵌套运行 (在当前 Wayland 中) ──
cmd_nested() {
    if [ ! -f "$BUILD_DIR/wjzos-compositor-native" ]; then
        cmd_build
    fi

    log "嵌套运行 (WAYLAND_DISPLAY=$WAYLAND_DISPLAY)..."
    log "按 Ctrl+Alt+Backspace 退出"

    WLR_BACKENDS=wayland \
    WLR_RENDERER=gles2 \
    "$BUILD_DIR/wjzos-compositor-native" \
        -c "$SCRIPT_DIR/config/compositor.json" \
        "$@"
}

# ── 无头测试 ──
cmd_headless() {
    if [ ! -f "$BUILD_DIR/wjzos-compositor-native" ]; then
        cmd_build
    fi

    log "无头模式测试..."

    # 使用 DRM render node (不需要 root)
    export WLR_BACKENDS=headless
    export WLR_RENDERER=gles2

    timeout 5 "$BUILD_DIR/wjzos-compositor-native" \
        -c "$SCRIPT_DIR/config/compositor.json" \
        "$@" 2>&1 | head -50

    log "无头测试完成"
}

# ── QEMU 运行 ──
cmd_run() {
    log "在 QEMU 中运行..."

    # 需要 rootfs 镜像
    if [ ! -f "$TEST_DIR/disk.img" ]; then
        warn "未找到 rootfs 镜像, 创建最小测试镜像..."
        cmd_create_rootfs
    fi

    # QEMU 参数
    QEMU_ARGS=(
        -m 1024
        -smp 2
        -enable-kvm 2>/dev/null || -cpu qemu64
        -device virtio-vga-gl -display sdl,gl=on
        -device virtio-keyboard-pci
        -device virtio-mouse-pci
        -device virtio-net-pci,netdev=net0
        -netdev user,id=net0
        -drive file="$TEST_DIR/disk.img",format=qcow2
        -boot c
    )

    log "启动 QEMU..."
    qemu-system-x86_64 "${QEMU_ARGS[@]}" "$@"
}

# ── 创建最小 rootfs ──
cmd_create_rootfs() {
    log "创建最小测试 rootfs..."

    mkdir -p "$TEST_DIR"

    # 创建 qcow2 磁盘
    qemu-img create -f qcow2 "$TEST_DIR/disk.img" 2G

    log "rootfs 创建完成"
    warn "需要手动安装 Arch Linux + WJZOS 到 $TEST_DIR/disk.img"
    warn "或者使用 postmarketOS 镜像"
}

# ── 运行测试客户端 ──
cmd_test_client() {
    if [ ! -f "$BUILD_DIR/test-client" ]; then
        log "编译测试客户端..."
        cc -o "$BUILD_DIR/test-client" \
            "$SCRIPT_DIR/test/test-client.c" \
            -lwayland-client -lwayland-cursor \
            $(pkg-config --cflags --libs cairo) \
            2>/dev/null || {
                err "测试客户端编译失败 (需要 libwayland-client-dev, libcairo2-dev)"
                exit 1
            }
    fi

    log "运行测试客户端..."
    "$BUILD_DIR/test-client"
}

# ── 主入口 ──
case "${1:-help}" in
    build)        cmd_build ;;
    run)          shift; cmd_run "$@" ;;
    nested)       shift; cmd_nested "$@" ;;
    headless)     shift; cmd_headless "$@" ;;
    rootfs)       cmd_create_rootfs ;;
    test-client)  cmd_test_client ;;
    *)
        echo "用法: $0 {build|run|nested|headless|rootfs|test-client}"
        echo ""
        echo "  build        编译合成器"
        echo "  run          在 QEMU 中运行"
        echo "  nested       在当前 Wayland 中嵌套运行"
        echo "  headless     无头模式测试"
        echo "  rootfs       创建测试 rootfs"
        echo "  test-client  运行测试客户端"
        ;;
esac
