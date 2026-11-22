#!/bin/bash
# 编译 wjz-settings, 输出写进日志文件 (便于边跑边看)
export PATH=/mingw64/bin:/usr/bin:/bin:$PATH
export HOME=/e/toolchain/msys64/home/18845
export CARGO_HOME=/e/toolchain/cargo-home
mkdir -p "$CARGO_HOME"
cd /e/wjzos/desktop/crates/wjz-settings || exit 1
LOG=/e/wjzos/build-test/cargo.log
: > "$LOG"
echo "HOME=$HOME  CARGO_HOME=$CARGO_HOME" >> "$LOG"
cargo build --release --color never >> "$LOG" 2>&1
echo "=== rc=$? ===" >> "$LOG"
