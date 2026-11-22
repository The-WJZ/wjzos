#!/bin/bash
set -euo pipefail

RED='\033[31m'; GREEN='\033[32m'; YELLOW='\033[33m'; CYAN='\033[36m'; BOLD='\033[1m'; NC='\033[0m'
banner() { echo -e "\n${CYAN}══════════════════════════════════════════${NC}"; echo -e "${BOLD}  $1${NC}"; echo -e "${CYAN}══════════════════════════════════════════${NC}\n"; }
info()   { echo -e "  ${CYAN}[$(date +%H:%M:%S)]${NC} $1"; }
success(){ echo -e "  ${GREEN}✓${NC} $1"; }
warn()   { echo -e "  ${YELLOW}⚠${NC} $1"; }
error()  { echo -e "  ${RED}✗${NC} $1" >&2; }
[[ $EUID -ne 0 ]] && { error "请用 sudo 运行"; exit 1; }

banner "WJZOS Android 子系统安装"

info "安装 Waydroid..."
pacman -S --noconfirm waydroid 2>/dev/null || {
    warn "pacman 中没有 waydroid，尝试从 AUR 安装..."
    sudo -u wz bash -c 'cd /tmp && git clone https://aur.archlinux.org/waydroid.git && cd waydroid && makepkg -si --noconfirm'
}
success "Waydroid 已安装"

info "初始化 Waydroid..."
waydroid init -s GAPPS 2>/dev/null || waydroid init
success "Waydroid 已初始化"

info "启动 Waydroid 服务..."
systemctl enable --now waydroid-container
success "Waydroid 容器服务已启动"

info "配置网络..."
cat > /etc/waydroid/nftables.conf <<'EOF'
table inet waydroid {
    chain forward {
        type filter hook forward priority 0; policy accept;
        iifname "waydroid0" accept
        oifname "waydroid0" ct state established,related accept
    }
    chain nat {
        type nat hook postrouting priority 100;
        oifname != "waydroid0" masquerade
    }
}
EOF
success "网络配置完成"

banner "Android 子系统安装完成"
echo -e "  ${CYAN}启动: waydroid show-full-ui${NC}"
echo -e "  ${CYAN}安装 APK: waydroid app install xxx.apk${NC}"
echo -e "  ${CYAN}列出应用: waydroid app list${NC}"