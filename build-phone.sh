#!/bin/bash
# ═══════════════════════════════════════════════════════════════
#  build-phone.sh — 一键构建 WJZOS 手机镜像
#
#  用法: ./build-phone.sh [pmbootstrap|local] [--device <设备>]
#    pmbootstrap — 使用 pmbootstrap 构建完整镜像 (推荐)
#    local       — 仅交叉编译，产物在 destdir-<arch>/
#
#  支持设备:
#    pinephone      — PinePhone (Allwinner A64)
#    pinephonepro   — PinePhone Pro (RK3399)
#    generic-x86    — 通用 x86_64 设备
#    generic-arm64  — 通用 ARM64 设备 (默认)
# ═══════════════════════════════════════════════════════════════
set -euo pipefail

RED='\033[31m'; GREEN='\033[32m'; CYAN='\033[36m'; BOLD='\033[1m'; NC='\033[0m'
info()   { echo -e "${CYAN}[build]${NC} $1"; }
success(){ echo -e "${GREEN}✓${NC} $1"; }
error()  { echo -e "${RED}✗${NC} $1" >&2; exit 1; }

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
MODE="${1:-local}"
DEVICE="${2:-}"

# 解析 --device 参数
if [[ "$DEVICE" == "--device" && -n "${3:-}" ]]; then
    DEVICE="$3"
fi
DEVICE="${DEVICE:-generic-arm64}"

case "$DEVICE" in
    pinephone)     ARCH="aarch64"; DEVICE_NAME="PinePhone" ;;
    pinephonepro)  ARCH="aarch64"; DEVICE_NAME="PinePhone Pro" ;;
    generic-arm64) ARCH="aarch64"; DEVICE_NAME="通用 ARM64" ;;
    generic-x86)   ARCH="x86_64";  DEVICE_NAME="通用 x86_64" ;;
    *)             ARCH="aarch64"; DEVICE_NAME="$DEVICE" ;;
esac

info "目标设备: $DEVICE_NAME ($ARCH)"

case "$MODE" in
    local)
        info "本地编译模式"

        # 构建 wjzkernel 微内核
        if [[ -d "$SCRIPT_DIR/wjzkernel" ]]; then
            info "构建 wjzkernel 微内核..."
            cd "$SCRIPT_DIR/wjzkernel"
            if command -v nasm &>/dev/null; then
                if [[ "$ARCH" == "aarch64" ]]; then
                    info "ARM64 内核需要交叉编译，跳过原生内核构建"
                else
                    make clean 2>/dev/null || true
                    make -j$(nproc)
                    success "wjzkernel 构建完成"
                    # 构建 initrd
                    if [[ -f "build-initrd.sh" ]]; then
                        bash build-initrd.sh "../build/initrd.img"
                        success "initrd 构建完成"
                    fi
                fi
            else
                info "缺少 nasm，跳过内核构建"
            fi
            cd "$SCRIPT_DIR"
        fi

        # 构建用户空间
        if [[ "$ARCH" == "aarch64" ]]; then
            if [[ -f "$SCRIPT_DIR/cross/build-aarch64.sh" ]]; then
                "$SCRIPT_DIR/cross/build-aarch64.sh"
                success "编译完成，产物在 destdir-aarch64/"
            else
                info "无交叉编译脚本，使用本地编译..."
                meson setup build --prefix=/usr 2>/dev/null || meson setup --reconfigure build --prefix=/usr
                meson compile -C build
                success "编译完成，产物在 build/"
            fi
        else
            meson setup build --prefix=/usr 2>/dev/null || meson setup --reconfigure build --prefix=/usr
            meson compile -C build
            success "编译完成，产物在 build/"
        fi

        # 构建完整 ISO (如果在 x86_64)
        if [[ "$ARCH" == "x86_64" && -f "$SCRIPT_DIR/wjzkernel/wjzkernel.bin" ]]; then
            info "构建可启动 ISO..."
            cd "$SCRIPT_DIR/wjzkernel"
            make iso 2>/dev/null && success "ISO 构建完成" || info "ISO 构建跳过 (需要 grub-mkrescue)"
            cd "$SCRIPT_DIR"
        fi
        ;;

    pmbootstrap)
        info "pmbootstrap 完整镜像构建"

        command -v pmbootstrap &>/dev/null || error "需要 pmbootstrap: pip3 install --user pmbootstrap"

        PMAPORTS_DIR="${PMAPORTS_DIR:-$HOME/.local/var/pmbootstrap/cache_git/pmaports}"
        if [[ -d "$PMAPORTS_DIR" ]]; then
            info "注册 WJZOS 设备到 pmaports..."
            mkdir -p "$PMAPORTS_DIR/device/wjzos"
            if [[ -d "$SCRIPT_DIR/pmbootstrap/device-wjzos-pinephone" ]]; then
                cp -a "$SCRIPT_DIR/pmbootstrap/device-wjzos-pinephone/"* "$PMAPORTS_DIR/device/wjzos/"
            fi
            mkdir -p "$PMAPORTS_DIR/main/wjzos-shell"
            if [[ -d "$SCRIPT_DIR/pmbootstrap/wjzos-shell" ]]; then
                cp -a "$SCRIPT_DIR/pmbootstrap/wjzos-shell/"* "$PMAPORTS_DIR/main/wjzos-shell/"
            fi
        fi

        if [[ ! -f "$HOME/.config/pmbootstrap.cfg" ]]; then
            echo "需要手动运行: pmbootstrap init"
            echo "选择: Vendor=wjzos, Device=$DEVICE, UI=none"
            echo "然后运行: pmbootstrap install"
            exit 0
        fi

        info "构建..."
        pmbootstrap install --sdcard /dev/mmcblk0 2>/dev/null || {
            info "无 SD 卡，导出镜像..."
            pmbootstrap export --image
            success "镜像已导出到 ~/.local/var/pmbootstrap/"
            echo ""
            echo "  烧录: pmbootstrap flasher --method=sd"
            echo "  或:   sudo dd if=~/.local/var/pmbootstrap/images/wjzos-$DEVICE.img of=/dev/sdX bs=4M status=progress"
        }
        success "构建完成！"
        ;;

    *)
        echo "用法: $0 [pmbootstrap|local] [--device <设备>]"
        echo ""
        echo "设备: pinephone, pinephonepro, generic-arm64, generic-x86"
        exit 1
        ;;
esac
