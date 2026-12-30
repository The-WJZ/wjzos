#!/bin/bash
# ?? QuickJS 2026-06-04 ?????x86_64-linux-musl static-pie?????? JS ?? quickjs
set -e
export PATH=/clang64/bin:/usr/bin:/bin:$PATH
ZIG=/e/toolchain/zig-windows-x86_64-0.13.0/zig.exe
SRC=/e/wjzos/worklines/node/engines/quickjs/quickjs-2026-06-04
OUT=/e/wjzos/worklines/node/engines/quickjs/out
mkdir -p "$OUT"
cd "$SRC"
VER=$(cat VERSION | tr -d '\r\n')
"$ZIG" cc -target x86_64-linux-musl -static -fPIE -pie -O2 \
  -D_GNU_SOURCE -DCONFIG_VERSION='"'"$VER"'"' \
  qjs.c qjs_node.c quickjs-libc.c quickjs.c libregexp.c libunicode.c cutils.c dtoa.c \
  -o "$OUT/quickjs" -lm -lpthread
ls -l "$OUT/quickjs"
