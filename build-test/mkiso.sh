#!/bin/bash
# mkiso.sh — [已废弃, 仅作兼容入口] 直接转给 mkhybrid.sh
#
# 旧做法是"以 wjzos-new.iso 为模板 replay": 只复制 El Torito 光盘引导项, 不带 MBR
# 分区表, dd 到 U 盘后 BIOS/UEFI 固件都看不到可引导设备 —— 那就是真机
# "UEFI 启动不了" 的根因。现在统一走 mkhybrid.sh 打混合 ISO (光盘 + U 盘,
# BIOS + UEFI 四种组合都可启动)。
#
# 用法: bash build-test/mkiso.sh [输出名]     (默认 wjzos-initrd.iso)
exec bash "$(dirname "$0")/mkhybrid.sh" "${1:-wjzos-initrd.iso}"
