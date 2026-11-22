#!/bin/bash
export PATH=/usr/bin:/bin:/mingw64/bin:$PATH
echo "=== grub ==="
pacman -Ss '^grub|^mingw-w64-.*grub' 2>&1 | head -10
echo "=== xorriso / mtools / dosfstools ==="
for p in xorriso mtools dosfstools; do
  pacman -Ss "^$p" 2>&1 | head -2
done
echo "=== 已装 ==="
for c in xorriso grub-mkrescue mcopy; do
  command -v $c >/dev/null 2>&1 && echo "$c: yes" || echo "$c: no"
done
