#!/bin/bash
export PATH=/usr/bin:/bin:$PATH
cd /e/wjzos || exit 1
echo "=== 新 ISO 的 El Torito ==="
xorriso -indev build-test/wjzos-new.iso -report_el_torito plain 2>&1 | grep -Ei 'boot|eltorito|volume' | head -20
echo "=== 树里的引导镜像 ==="
ls -la build-test/isoroot/boot/grub/i386-pc/eltorito.img build-test/isoroot/efi.img 2>&1
echo "=== 旧 ISO 的 boot 相关文件 ==="
ls -la build-test/isoroot/boot/ 2>/dev/null | head
echo "=== 新 ISO 目录 ==="
xorriso -indev build-test/wjzos-new.iso -ls /boot/grub/i386-pc 2>&1 | head -8
