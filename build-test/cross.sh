#!/bin/bash
# 用 clang --target=x86_64-unknown-elf + ld.lld 交叉编译内核 (MSYS2)
export PATH=/mingw64/bin:/usr/bin:/bin:$PATH
cd /e/wjzos/WJZKernel || exit 1

CCX="clang --target=x86_64-unknown-elf"
echo "== 单文件交叉编译测试 =="
$CCX -c boot.S -o /tmp/tboot.o 2>&1 | head -20
if [ -f /tmp/tboot.o ]; then
  od -An -tx1 -N4 /tmp/tboot.o
fi
echo "== objcopy 能力 =="
objcopy -O binary /tmp/tboot.o /tmp/tboot.bin 2>&1 | head -3 && echo "objcopy ok"
llvm-objcopy --version 2>/dev/null | head -1 || echo "no llvm-objcopy"
