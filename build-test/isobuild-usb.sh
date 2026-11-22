#!/bin/bash
# 打成可直接 dd 到 U 盘的混合 ISO。注意: 不用 heredoc (会卡), 用 printf 写 grub.cfg。
export PATH=/usr/bin:/bin:/mingw64/bin:$PATH
set -u
cd /e/wjzos || exit 1
OLD=build-test/WJZKernel-old.iso
ROOT=build-test/isoroot
OUT=build-test/wjzos-usb.iso
MBR=build-test/mbr512.bin

echo "[1/4] 提取旧 ISO 文件树"
rm -rf "$ROOT"
mkdir -p "$ROOT"
xorriso -osirrox on -indev "$OLD" -extract / "$ROOT" >/dev/null 2>&1
chmod -R u+w "$ROOT"
echo "    文件数: $(find "$ROOT" -type f | wc -l)"

echo "[2/4] 放新内核 + 写 grub.cfg"
cp WJZKernel/WJZKernel.elf "$ROOT/boot/WJZKernel.elf"
printf '%s\n' \
 'set timeout=0' \
 'set default=0' \
 'insmod all_video' \
 'insmod multiboot2' \
 'menuentry "WJZOS" {' \
 '    multiboot2 /boot/WJZKernel.elf' \
 '    boot' \
 '}' > "$ROOT/boot/grub/grub.cfg"
ls -la "$ROOT/boot/WJZKernel.elf" "$MBR"

echo "[3/4] xorriso 打包 (BIOS MBR + El Torito + GPT ESP)"
rm -f "$OUT"
xorriso -as mkisofs \
  -iso-level 3 -full-iso9660-filenames -V "WJZOS" \
  -b boot/grub/i386-pc/eltorito.img -no-emul-boot -boot-load-size 4 -boot-info-table \
  --grub2-mbr "$MBR" \
  -eltorito-alt-boot -e efi.img -no-emul-boot -boot-load-size 5760 \
  -isohybrid-gpt-basdat \
  -append_partition 2 0xef "$ROOT/efi.img" \
  -efi-boot-part --efi-boot-image \
  -o "$OUT" "$ROOT" 2>&1 | tail -5
ls -la "$OUT" 2>/dev/null

echo "[4/4] 系统区报告"
xorriso -indev "$OUT" -report_system_area plain 2>&1 | grep -Ei 'Boot record|System area summary|MBR partition  |GPT start and size|El Torito img path' | head -10
