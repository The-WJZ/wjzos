#!/bin/bash
# 主机侧编译/测试脚本 (MSYS2 mingw64)
# 用法: bash build-test/check.sh
set -u
export PATH=/usr/bin:/bin:/mingw64/bin:$PATH
cd /e/wjzos || exit 1
CC=/mingw64/bin/gcc.exe
mkdir -p build-test

echo "===== 1) MiniPy 主机测试版编译 ====="
$CC -std=c17 -O2 -Wall -Wextra -DWJZPY_HOST -IWJZKernel \
    WJZKernel/py.c -o build-test/pymini.exe 2>&1 | head -60
echo "gcc rc=${PIPESTATUS[0]}"
