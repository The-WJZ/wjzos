#!/bin/bash
# Use this rustc to build core itself.
# Upstream rust-std core metadata does not match the MSYS2 rustc (E0514).
set -e
export PATH=/mingw64/bin:$PATH
export RUSTC_BOOTSTRAP=1
SRC=/mingw64/lib/rustlib/src/rust/library
DST=/mingw64/lib/rustlib/x86_64-unknown-none/lib

test -f "$SRC/core/src/lib.rs" || { echo "missing rust-src"; exit 1; }

rm -f "$DST"/libcore-*.rlib "$DST"/libcore-*.rmeta
mkdir -p "$DST"

rustc --edition=2024 --crate-name core --crate-type lib \
  --target x86_64-unknown-none \
  -C opt-level=2 -C panic=immediate-abort -C debuginfo=0 -C embed-bitcode=no \
  -Zunstable-options -Z force-unstable-if-unmarked \
  "$SRC/core/src/lib.rs" \
  -o "$DST/libcore.rlib"

ls -la "$DST"/libcore.rlib

echo "===== probe ====="
cd /e/wjzos/build-test/rustprobe
rustc --target x86_64-unknown-none --crate-type staticlib \
  -C panic=immediate-abort -C overflow-checks=off -Zunstable-options -O \
  -o libstore.a lib.rs
ls -la libstore.a
