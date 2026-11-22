#!/bin/bash
set -euo pipefail

RED='\033[31m'; GREEN='\033[32m'; YELLOW='\033[33m'; CYAN='\033[36m'; BOLD='\033[1m'; NC='\033[0m'
banner() { echo -e "\n${CYAN}══════════════════════════════════════════${NC}"; echo -e "${BOLD}  $1${NC}"; echo -e "${CYAN}══════════════════════════════════════════${NC}\n"; }
info()   { echo -e "  ${CYAN}[$(date +%H:%M:%S)]${NC} $1"; }
success(){ echo -e "  ${GREEN}✓${NC} $1"; }
warn()   { echo -e "  ${YELLOW}⚠${NC} $1"; }

# [FIX] 检测包管理器
pkg_install() {
    if command -v pacman &>/dev/null; then
        pacman -S --noconfirm "$@" 2>/dev/null
    elif command -v apk &>/dev/null; then
        apk add "$@" 2>/dev/null
    elif command -v apt &>/dev/null; then
        apt install -y "$@" 2>/dev/null
    elif command -v dnf &>/dev/null; then
        dnf install -y "$@" 2>/dev/null
    else
        warn "未找到包管理器，跳过安装: $*"
        return 1
    fi
}

banner "WJZOS 硬件适配"

GPU=$(lspci 2>/dev/null | grep -i 'vga\|3d\|display' | head -1)

if echo "$GPU" | grep -qi nvidia; then
    info "检测到 NVIDIA 显卡"
    info "安装 NVIDIA 驱动..."
    pkg_install nvidia nvidia-utils && success "NVIDIA 驱动已安装" || warn "NVIDIA 驱动安装失败"
    cat > /etc/modprobe.d/nvidia.conf <<'EOF'
options nvidia-drm modeset=1
EOF
    success "NVIDIA DRM 已启用"
elif echo "$GPU" | grep -qi amd; then
    info "检测到 AMD 显卡"
    info "安装 AMD 驱动..."
    pkg_install mesa vulkan-radeon && success "AMD 驱动已安装" || warn "AMD 驱动安装失败"
elif echo "$GPU" | grep -qi intel; then
    info "检测到 Intel 显卡"
    info "安装 Intel 驱动..."
    pkg_install mesa vulkan-intel && success "Intel 驱动已安装" || warn "Intel 驱动安装失败"
fi

if lsusb 2>/dev/null | grep -qi bluetooth; then
    info "检测到蓝牙适配器"
    pkg_install bluez bluez-utils && success "蓝牙已安装" || warn "蓝牙安装失败"
fi

if ls /sys/class/net/wl* 2>/dev/null | head -1 > /dev/null 2>&1; then
    info "检测到 Wi-Fi 适配器"
    pkg_install iwd && success "IWD 已安装" || warn "IWD 安装失败"
fi

if [[ -f /sys/class/power_supply/BAT0/capacity ]]; then
    info "检测到电池，配置电源管理..."
    pkg_install tlp && success "TLP 已安装" || warn "TLP 安装失败"
    systemctl enable tlp 2>/dev/null || true
fi

banner "硬件适配完成"