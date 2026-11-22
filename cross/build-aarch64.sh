#!/bin/bash
# ═══════════════════════════════════════════════════════════════
#  build-aarch64.sh — 交叉编译 WJZOS 到 aarch64
#
#  依赖: apt install gcc-aarch64-linux-gnu g++-aarch64-linux-gnu
#        apt install meson ninja-build
#        apt install libgtk-4-dev:arm64 ... (或用 sysroot)
#
#  用法: ./cross/build-aarch64.sh [sysroot]
# ═══════════════════════════════════════════════════════════════
set -euo pipefail

RED='\033[31m'; GREEN='\033[32m'; CYAN='\033[36m'; BOLD='\033[1m'; NC='\033[0m'
info()   { echo -e "${CYAN}[build]${NC} $1"; }
success(){ echo -e "${GREEN}✓${NC} $1"; }
error()  { echo -e "${RED}✗${NC} $1" >&2; }

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
CROSS_FILE="$SCRIPT_DIR/aarch64.ini"
BUILD_DIR="$PROJECT_DIR/builddir-aarch64"
SYSROOT="${1:-}"

# 检查交叉编译器
command -v aarch64-linux-gnu-gcc &>/dev/null || {
    error "需要交叉编译器: apt install gcc-aarch64-linux-gnu g++-aarch64-linux-gnu"
    exit 1
}

# 如果提供了 sysroot，更新 cross 文件
if [[ -n "$SYSROOT" && -d "$SYSROOT" ]]; then
    info "使用 sysroot: $SYSROOT"
    cat > "$CROSS_FILE" <<EOF
[binaries]
c = 'aarch64-linux-gnu-gcc'
cpp = 'aarch64-linux-gnu-g++'
ar = 'aarch64-linux-gnu-ar'
strip = 'aarch64-linux-gnu-strip'
pkgconfig = 'pkg-config'

[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'

[properties]
needs_exe_wrapper = true
sys_root = '$SYSROOT'
pkg_config_libdir = '$SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig:$SYSROOT/usr/lib/pkgconfig:$SYSROOT/usr/share/pkgconfig'
EOF
fi

info "配置 WJZOS aarch64 构建..."
meson setup "$BUILD_DIR" "$PROJECT_DIR" \
    --cross-file="$CROSS_FILE" \
    --prefix=/usr \
    --buildtype=release \
    -Dc_std=c17 \
    -Dwarning_level=2 \
    || { error "meson setup 失败"; exit 1; }

info "编译..."
ninja -C "$BUILD_DIR" || { error "编译失败"; exit 1; }

info "安装到 destdir..."
DESTDIR="$PROJECT_DIR/destdir-aarch64" ninja -C "$BUILD_DIR" install

success "交叉编译完成！"
echo ""
echo -e "  ${BOLD}产物目录:${NC} $PROJECT_DIR/destdir-aarch64/"
echo ""
find "$PROJECT_DIR/destdir-aarch64" -type f -executable | sort | while read f; do
    echo "  $(file "$f" | grep -o 'ELF.*' | head -1)"
    echo "    → $f"
done
