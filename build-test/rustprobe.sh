#!/bin/bash
export PATH=/usr/bin:/bin:/mingw64/bin:$PATH
echo "=== 已有 rust/cargo? ==="
for c in rustc cargo rustup; do command -v $c >/dev/null 2>&1 && echo "$c: $(command -v $c)" || echo "$c: 无"; done
echo "=== pacman 里的 rust ==="
pacman -Ss '^mingw-w64-(x86_64|clang-x86_64)-rust$' 2>&1 | head -6
