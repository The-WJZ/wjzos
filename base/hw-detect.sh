#!/bin/bash
# 硬件检测脚本
set -euo pipefail

RED='\033[31m'; GREEN='\033[32m'; YELLOW='\033[33m'; CYAN='\033[36m'; BOLD='\033[1m'; NC='\033[0m'
banner() { echo -e "\n${CYAN}══════════════════════════════════════════${NC}"; echo -e "${BOLD}  $1${NC}"; echo -e "${CYAN}══════════════════════════════════════════${NC}\n"; }
info()   { echo -e "  ${CYAN}[$(date +%H:%M:%S)]${NC} $1"; }
success(){ echo -e "  ${GREEN}✓${NC} $1"; }
warn()   { echo -e "  ${YELLOW}⚠${NC} $1"; }
error()  { echo -e "  ${RED}✗${NC} $1" >&2; }
section(){ echo -e "\n  ${BOLD}── $1 ──${NC}"; }

banner "WJZOS 硬件检测"

section "CPU"
CPU_MODEL=$(grep "model name" /proc/cpuinfo | head -1 | cut -d: -f2 | xargs)
CPU_CORES=$(nproc)
info "型号: $CPU_MODEL"
info "核心: $CPU_CORES"

section "内存"
MEM_TOTAL=$(grep MemTotal /proc/meminfo | awk '{print int($2/1024)}')
info "总计: ${MEM_TOTAL}MB"

section "GPU"
GPU_INFO=$(lspci 2>/dev/null | grep -iE 'vga|3d|display' | head -3)
if [[ -n "$GPU_INFO" ]]; then
    echo "$GPU_INFO" | while read -r line; do info "$line"; done
else
    warn "未检测到独立显卡"
fi

section "存储"
lsblk -d -o NAME,SIZE,TYPE,MODEL 2>/dev/null | head -10

section "网络"
for dev in /sys/class/net/*/wireless; do
    [[ -d $dev ]] && info "Wi-Fi: $(basename "$(dirname "$dev")")"
done
for dev in /sys/class/net/en*; do
    [[ -e $dev ]] && info "以太网: $(basename "$dev")"
done
hciconfig 2>/dev/null | grep -q "hci" && info "蓝牙: 可用" || warn "蓝牙: 未检测到"

section "触摸屏"
lsinput 2>/dev/null | grep -qi touch && info "触摸屏: 可用" || warn "触摸屏: 未检测到"

section "摄像头"
ls /dev/video* 2>/dev/null && info "摄像头: 可用" || warn "摄像头: 未检测到"

section "电池"
if [[ -f /sys/class/power_supply/BAT0/capacity ]]; then
    PCT=$(cat /sys/class/power_supply/BAT0/capacity)
    STATUS=$(cat /sys/class/power_supply/BAT0/status)
    info "电量: ${PCT}% ($STATUS)"
else
    info "无电池 (台式机)"
fi

banner "检测完成"