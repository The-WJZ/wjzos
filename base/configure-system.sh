#!/bin/bash
set -euo pipefail
RED='\033[31m'; GREEN='\033[32m'; YELLOW='\033[33m'; CYAN='\033[36m'; BOLD='\033[1m'; NC='\033[0m'
banner() { echo -e "\n${CYAN}══════════════════════════════════════════${NC}"; echo -e "${BOLD}  $1${NC}"; echo -e "${CYAN}══════════════════════════════════════════${NC}\n"; }
info()   { echo -e "  ${CYAN}[$(date +%H:%M:%S)]${NC} $1"; }
success(){ echo -e "  ${GREEN}✓${NC} $1"; }
warn()   { echo -e "  ${YELLOW}⚠${NC} $1"; }
error()  { echo -e "  ${RED}✗${NC} $1" >&2; }
[[ $EUID -ne 0 ]] && { error "请用 sudo 运行"; exit 1; }

banner "WJZOS 系统配置"

info "配置 Sway 桌面..."
mkdir -p /etc/sway
cat > /etc/sway/config.d/wjzos.conf <<'CONF'
set $mod Mod4
font pango:Noto Sans CJK SC 11
default_border pixel 2
gaps inner 4
gaps outer 0

exec_always wjzos-shell
exec_always xembedsniproxy
exec_always fcitx5 -d --replace
exec_always wl-paste --type text --watch cliphist store
exec_always wl-paste --type image --watch cliphist store

output * bg #08080c solid_color

input type:touchpad { tap enabled; natural_scroll enabled; dwt enabled; pointer_accel 0.3 }
input type:touch { map_to_output * }
input type:pointer { accel_profile flat; pointer_accel 0 }

bindsym $mod+Return exec wjzos-terminal
bindsym $mod+q kill
bindsym $mod+Shift+e exec swaymsg exit
bindsym $mod+f fullscreen toggle
bindsym $mod+Shift+s exec grim -g "$(slurp)" - | wl-copy
bindsym $mod+v exec cliphist list | wofi --dmenu | cliphist decode | wl-copy

for_window [app_id="org.wjzos.settings"]  floating enable, resize set 400 700
for_window [app_id="org.wjzos.terminal"]  floating enable, resize set 700 450
for_window [app_id="org.wjzos.calc"]      floating enable, resize set 320 480
for_window [app_id="org.wjzos.clock"]     floating enable, resize set 360 500
for_window [app_id="org.wjzos.store"]     floating enable, resize set 500 700
for_window [app_id="Waydroid"]            fullscreen enable
CONF
success "Sway 配置完成"

info "配置 PipeWire..."
systemctl --user enable pipewire pipewire-pulse wireplumber 2>/dev/null || true
success "PipeWire 配置完成"

info "配置 SDDM..."
cat > /etc/sddm.conf <<'SDDM'
[General]
DisplayServer=wayland
[Wayland]
CompositorCommand=/usr/bin/wjzos-compositor
[Theme]
Current=maldives
SDDM
systemctl enable sddm 2>/dev/null || true
success "SDDM 配置完成"

info "配置 NetworkManager..."
systemctl enable NetworkManager 2>/dev/null || true
success "NetworkManager 配置完成"

info "配置 TLP 电源管理..."
systemctl enable tlp 2>/dev/null || true
success "TLP 配置完成"

info "配置蓝牙..."
systemctl enable bluetooth 2>/dev/null || true
success "蓝牙配置完成"

info "配置输入法..."
cat > /etc/environment.d/fcitx5.conf <<'IME'
GTK_IM_MODULE=fcitx
QT_IM_MODULE=fcitx
XMODIFIERS=@im=fcitx
INPUT_METHOD=fcitx
IME
success "Fcitx5 输入法配置完成"

banner "系统配置完成"
echo -e "  请重启以启动桌面环境"