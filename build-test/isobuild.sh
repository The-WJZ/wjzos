#!/bin/bash
# 用旧 ISO 里提取出来的 GRUB 引导链 + 新内核, 重新打一个可引导 ISO (BIOS + UEFI)
export PATH=/usr/bin:/bin:/mingw64/bin:$PATH
set -u
cd /e/wjzos || exit 1
ROOT=build-test/isoroot
OUT=build-test/wjzos-new.iso

echo "===== 放新内核 ====="
chmod u+w "$ROOT/boot/WJZKernel.elf" 2>/dev/null
cp WJZKernel/WJZKernel.elf "$ROOT/boot/WJZKernel.elf"
ls -la "$ROOT/boot/WJZKernel.elf"

cat > "$ROOT/boot/grub/grub.cfg" <<'EOF'
set timeout=0
set default=0
insmod all_video
insmod multiboot2
menuentry "WJZOS" {
    multiboot2 /boot/WJZKernel.elf
    boot
}
EOF

echo "===== 重新打包 ====="
rm -f "$OUT"
xorriso -as mkisofs \
  -o "$OUT" \
  -b boot/grub/i386-pc/eltorito.img -no-emul-boot -boot-load-size 4 -boot-info-table \
  -eltorito-alt-boot \
  -e efi.img -no-emul-boot -boot-load-size 5760 \
  "$ROOT" 2>&1 | tail -4
ls -la "$OUT" 2>/dev/null

echo "===== El Torito 条目 ====="
xorriso -indev "$OUT" -report_el_torito plain 2>&1 | grep -Ei 'El Torito (boot img|img path)' | head -8
