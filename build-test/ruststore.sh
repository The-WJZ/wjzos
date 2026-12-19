#!/bin/bash
# 单独编 Rust 商店模块，便于快速迭代
set -e
export PATH=/mingw64/bin:$PATH
export RUSTC_BOOTSTRAP=1
cd /e/wjzos/WJZKernel/ruststore
cargo build --release --target x86_64-unknown-none -Z build-std=core,compiler_builtins
ls -la target/x86_64-unknown-none/release/libwjzstore.a
