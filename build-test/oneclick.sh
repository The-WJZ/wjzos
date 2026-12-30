#!/bin/bash
# oneclick.sh — 一条命令从源码到可启动 ISO
#
#   内核编译 (clang x86_64-unknown-elf + zig lld)
#   → 环 3 用户程序 + cpio initrd
#   → 用 mkhybrid.sh 打混合 ISO (光盘 BIOS/UEFI + dd 到 U 盘 BIOS/UEFI 都能启动)
#   → 复制到 build/ 并以版本号命名
#
# 用法:
#   bash build-test/oneclick.sh          # 增量
#   bash build-test/oneclick.sh clean    # 先 make clean
#
# 退出码: 0 成功, 非 0 表示某一步失败(日志末尾已打印)

set -o pipefail
cd /e/wjzos/build-test || { echo "找不到 /e/wjzos/build-test"; exit 1; }

CLEAN="${1:-}"
LOG=/tmp/wjzos-oneclick.log
: > "$LOG"

step() { echo; echo "===== $* ====="; }

fail() {
  echo
  echo "!! $1 失败, 日志末尾:"
  tail -n 30 "$LOG"
  exit 1
}

VER=$(grep -o 'WJZ_VERSION "[0-9][0-9.]*"' ../WJZKernel/WJZKernel.h | head -1 | sed 's/.*"\(.*\)"/\1/')
[ -n "$VER" ] || VER=unknown
echo "WJZOS 版本: $VER"

step "1/3 编译内核"
bash kernel.sh $CLEAN >>"$LOG" 2>&1
grep -q "link rc=0" "$LOG" || fail "内核编译/链接"
grep -q "objcopy rc=0" "$LOG" || fail "objcopy"

step "2/3 生成 initrd"
bash mkinitrd.sh >>"$LOG" 2>&1 || fail "initrd"
[ -s initrd.cpio ] || fail "initrd.cpio 为空"

step "3/3 打包 ISO (混合 ISO: 光盘 BIOS/UEFI + U 盘 BIOS/UEFI)"
bash mkhybrid.sh wjzos-initrd.iso >>"$LOG" 2>&1 || fail "ISO"
[ -s wjzos-initrd.iso ] || fail "wjzos-initrd.iso 不存在"

mkdir -p ../build
cp -f wjzos-initrd.iso "wjzos-$VER.iso"
cp -f wjzos-initrd.iso ../build/"wjzos-$VER.iso"
cp -f wjzos-initrd.iso wjzos.iso

echo
echo "===== 完成 ====="
ls -l "wjzos-$VER.iso" ../build/"wjzos-$VER.iso" | sed 's/^/  /'
echo
echo "  测试(BIOS/UEFI 光盘): qemu-system-x86_64 -M q35,usb=on -device usb-kbd -device usb-tablet \\"
echo "          -cdrom build-test/wjzos-initrd.iso -m 256 -serial stdio"
echo "  测试(模拟 U 盘):      同上, 把 -cdrom 换成 -drive file=build-test/wjzos-initrd.iso,format=raw,if=ide"
echo "  UEFI 需关 Secure Boot (bootx64.efi 未签名)"
