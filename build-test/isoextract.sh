#!/bin/bash
# 从旧的 WJZKernel.iso 里取出 GRUB 引导链, 用新内核重新打包成可引导 ISO
#
# 为什么绕这一圈: 这台机器上没有 grub-mkrescue (MSYS2 不提供 grub 包),
# 而 QEMU 的 -kernel 只认 Multiboot1 + ELF32, 我们的内核是 ELF64/MB2。
# 旧 ISO 里已经有一份能用的 GRUB BIOS 引导镜像, 把它抠出来复用即可。
export PATH=/usr/bin:/bin:/mingw64/bin:$PATH
set -u
cd /e/wjzos || exit 1
OLD=build-test/WJZKernel-old.iso
ROOT=build-test/isoroot
BOOTIMG=build-test/bootimg
OUT=build-test/wjzos-new.iso

rm -rf "$ROOT" "$BOOTIMG"
mkdir -p "$ROOT" "$BOOTIMG"

echo "===== 1) 提取 ISO 文件树 ====="
xorriso -osirrox on -indev "$OLD" -extract / "$ROOT" 2>&1 | tail -3
echo "文件树:"; find "$ROOT" -maxdepth 3 -type d | head -10

echo "===== 2) 提取 El Torito 引导镜像 ====="
xorriso -indev "$OLD" -report_el_torito plain 2>&1 | head -20
xorriso -osirrox on -indev "$OLD" -extract_boot_images "$BOOTIMG" 2>&1 | tail -5
ls -la "$BOOTIMG" 2>/dev/null

echo "===== 3) 看 grub.cfg ====="
cat "$ROOT/boot/grub/grub.cfg" 2>/dev/null | head -20
ls "$ROOT/boot/grub/" 2>/dev/null | head
