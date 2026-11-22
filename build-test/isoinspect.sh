#!/bin/bash
export PATH=/usr/bin:/bin:$PATH
cd /e/wjzos || exit 1
echo "=== ISO 里 i386-pc 模块是否含 multiboot2 ==="
xorriso -indev build-test/wjzos-new.iso -find /boot/grub/i386-pc -name 'multiboot*' 2>&1 | head -10
echo "=== grub.cfg ==="
xorriso -indev build-test/wjzos-new.iso -osirrox on -extract /boot/grub/grub.cfg /tmp/g.cfg >/dev/null 2>&1
cat /tmp/g.cfg
echo "=== 内核在不在 ==="
xorriso -indev build-test/wjzos-new.iso -find /boot -name 'WJZKernel.elf' -exec lsdl 2>&1 | head -3
