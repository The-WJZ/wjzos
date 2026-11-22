#!/bin/bash
export PATH=/usr/bin:/bin:/mingw64/bin:$PATH
echo "=== qemu 包 ==="
pacman -Ss '^mingw-w64-x86_64-qemu' 2>&1 | head -6
echo "=== ovmf 包 ==="
pacman -Ss 'ovmf' 2>&1 | head -6
echo "=== grub 包(有没有 grub-mkrescue) ==="
pacman -Ss '^mingw-w64-x86_64-grub|^grub' 2>&1 | head -6
echo "=== xorriso / mkisofs ==="
pacman -Ss '^mingw-w64-x86_64-(xorriso|libisoburn)|^cdrtools' 2>&1 | head -6
