#!/bin/bash
# mkiso.sh — 用已有的可启动 ISO 当模板, 换掉内核 + 加上 initrd
#
# 本机没有 grub-mkrescue, 所以拿 build-test/wjzos-new.iso (BIOS+EFI 引导结构
# 都齐) 当底板: xorriso 的 "-boot_image any replay" 会把原来的 El Torito /
# EFI 启动镜像原样带上, 只替换我们 map 进去的文件。
#
# 产物: build-test/wjzos-initrd.iso
#
# 用法: bash build-test/mkiso.sh

set -e
cd /e/wjzos/build-test || exit 1

TEMPLATE=wjzos-new.iso
KERNEL=/e/wjzos/WJZKernel/WJZKernel.elf
OUT=wjzos-initrd.iso

for f in "$TEMPLATE" "$KERNEL" initrd.cpio grub.cfg; do
  [ -e "$f" ] || { echo "缺少 $f"; exit 1; }
done

rm -f "$OUT"

xorriso -indev "$TEMPLATE" -outdev "$OUT" \
        -boot_image any replay \
        -map "$KERNEL"   /boot/WJZKernel.elf \
        -map initrd.cpio /boot/initrd.cpio \
        -map grub.cfg    /boot/grub/grub.cfg \
        2>&1 | grep -E "xorriso|Failed|fatal" | tail -12

echo "--- ISO 里的引导相关文件 ---"
xorriso -indev "$OUT" -find /boot 2>/dev/null | head -10
ls -la "$OUT"
