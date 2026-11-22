#!/bin/bash
set -euo pipefail

RED='\033[31m'; GREEN='\033[32m'; YELLOW='\033[33m'; CYAN='\033[36m'; BOLD='\033[1m'; NC='\033[0m'
banner() { echo -e "\n${CYAN}══════════════════════════════════════════${NC}"; echo -e "${BOLD}  $1${NC}"; echo -e "${CYAN}══════════════════════════════════════════${NC}\n"; }
info()   { echo -e "  ${CYAN}[$(date +%H:%M:%S)]${NC} $1"; }
success(){ echo -e "  ${GREEN}✓${NC} $1"; }
warn()   { echo -e "  ${YELLOW}⚠${NC} $1"; }
error()  { echo -e "  ${RED}✗${NC} $1" >&2; }
[[ $EUID -ne 0 ]] && { error "请用 sudo 运行"; exit 1; }

banner "WJZOS Windows 兼容层安装"

info "安装 Wine..."
pacman -S --noconfirm wine wine-mono wine-gecko winetricks lib32-mesa lib32-vulkan-icd-loader
success "Wine 已安装"

info "创建默认 Wine 前缀..."
sudo -u wz bash <<'USERSCRIPT'
export WINEPREFIX="$HOME/.wine"
export WINEARCH="win64"
wineboot --init 2>/dev/null || true
winetricks -q vcrun2019 dxvk 2>/dev/null || true
USERSCRIPT
success "Wine 前缀已创建"

info "安装 DXVK..."
sudo -u wz bash <<'USERSCRIPT'
export WINEPREFIX="$HOME/.wine"
winetricks -q dxvk 2>/dev/null || warn "DXVK 安装失败，可稍后手动安装"
USERSCRIPT

info "创建共享目录..."
mkdir -p /opt/wpk/apps/wine
chown wz:wz /opt/wpk/apps/wine
success "共享目录已创建"

banner "Windows 兼容层安装完成"
echo -e "  ${CYAN}运行 exe: wine program.exe${NC}"
echo -e "  ${CYAN}安装 .wpk: wpk install app.wpk${NC}"