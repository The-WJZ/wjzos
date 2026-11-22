#!/bin/bash
export PATH=/usr/bin:/bin:$PATH
echo "=== clang64 仓库里的 clang/lld ==="
pacman -Ss 'mingw-w64-clang-x86_64-clang$' 2>&1 | head -4
pacman -Ss 'mingw-w64-clang-x86_64-lld' 2>&1 | head -4
echo "=== mingw64 仓库里的 clang ==="
pacman -Ss 'mingw-w64-x86_64-clang' 2>&1 | head -4
