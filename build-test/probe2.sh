#!/bin/bash
export PATH=/usr/bin:/bin:/mingw64/bin:$PATH
echo "=== edk2 / ovmf ==="
pacman -Ss edk2 2>&1 | head -6
pacman -Ss ovmf 2>&1 | head -4
echo "=== iso 工具 ==="
for p in xorriso libisoburn cdrtools cdrkit mkisofs genisoimage p7zip; do
  echo "--- $p"
  pacman -Ss "^$p" 2>&1 | head -2
done
echo "=== 已装? ==="
for c in xorriso mkisofs 7z; do
  command -v $c >/dev/null 2>&1 && echo "$c: yes" || echo "$c: no"
done
