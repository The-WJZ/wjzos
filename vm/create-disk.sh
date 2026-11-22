#!/bin/bash
set -euo pipefail

RED='\033[31m'; GREEN='\033[32m'; CYAN='\033[36m'; BOLD='\033[1m'; NC='\033[0m'
banner() { echo -e "\n${CYAN}══════════════════════════════════════════${NC}"; echo -e "${BOLD}  $1${NC}"; echo -e "${CYAN}══════════════════════════════════════════${NC}\n"; }
info()   { echo -e "  ${CYAN}[$(date +%H:%M:%S)]${NC} $1"; }
success(){ echo -e "  ${GREEN}✓${NC} $1"; }

DISK_SIZE="${1:-40G}"
DISK_PATH="${2:-$(dirname "$0")/../build/wjzos.qcow2}"

banner "WJZOS 虚拟磁盘创建"
mkdir -p "$(dirname "$DISK_PATH")"

info "创建磁盘: $DISK_PATH ($DISK_SIZE)"
qemu-img create -f qcow2 "$DISK_PATH" "$DISK_SIZE"
success "磁盘已创建"
ls -lh "$DISK_PATH"