#!/bin/bash
export PATH=/usr/bin:/bin:/mingw64/bin:$PATH
echo "=== xorriso isohybrid 相关选项 ==="
xorriso -as mkisofs -help 2>&1 | grep -i -E 'isohybrid|grub2-mbr|efi-boot-part|append_partition' | head -20
echo
echo "=== 旧 ISO 的分区表 / MBR 信息 ==="
xorriso -indev /e/wjzos/build-test/WJZKernel-old.iso -report_system_area plain 2>&1 | head -30
