#!/bin/bash
# build_uiapps.sh —— 构建独立用户态 GUI 应用（ring-3 ELF，输出到 build-test/ui-build/）
#   files / notes / calc / store：Rust（userapps crate）
#   settings / browser：C（使用 wjz_gui_client.c 显示列表客户端）
set -e
export PATH=/mingw64/bin:/clang64/bin:/usr/bin:/bin:$PATH
cd /e/wjzos/build-test
mkdir -p ui-build
CCX="clang --target=x86_64-unknown-elf"
CFLAGS="-ffreestanding -nostdlib -O2 -fno-pic -fno-stack-protector -mcmodel=large -fno-builtin -Wno-unused-function -Wno-unused-variable -Wno-parentheses -Wno-pointer-sign"

echo "===== 构建 Rust 用户态应用（userapps） ====="
( export RUSTC_BOOTSTRAP=1
  cd /e/wjzos/userapps || exit 1
  cargo build --release --target x86_64-unknown-none -Z build-std=core,compiler_builtins 2>&1 | tail -4 )
RS=/e/wjzos/userapps/target/x86_64-unknown-none/release/libwjzapps.a
[ -f "$RS" ] || { echo "!! 缺少 $RS"; exit 1; }

$CCX $CFLAGS -c user/wjz_gui_client.c -o ui-build/wjz_gui_client.o
$CCX $CFLAGS -c user/mini_libc.c -o ui-build/mini_libc.o

link_app() {
  id=$1; main=$2; out=$3; objs="$4"
  $CCX -c user/app_stub.S -DAPP_ID=$id -DAPP_MAIN=$main -o ui-build/stub_$out.o
  $CCX $CFLAGS -fuse-ld=lld -Wl,-T,user/user.ld -Wl,-e,_start -Wl,--build-id=none \
    -Wl,--whole-archive "$RS" -Wl,--no-whole-archive \
    ui-build/wjz_gui_client.o ui-build/mini_libc.o $objs ui-build/stub_$out.o \
    -o ui-build/$out.elf
  echo "  $out.elf $(stat -c %s ui-build/$out.elf) bytes"
}

# C 应用不链接 Rust 静态库，避免把应用商店的 512KB 下载缓冲带进来
link_c_app() {
  id=$1; main=$2; out=$3; objs="$4"
  $CCX -c user/app_stub.S -DAPP_ID=$id -DAPP_MAIN=$main -o ui-build/stub_$out.o
  $CCX $CFLAGS -fuse-ld=lld -Wl,-T,user/user.ld -Wl,-e,_start -Wl,--build-id=none \
    ui-build/wjz_gui_client.o ui-build/mini_libc.o $objs ui-build/stub_$out.o \
    -o ui-build/$out.elf
  echo "  $out.elf $(stat -c %s ui-build/$out.elf) bytes"
}

echo "===== 链接 Rust 应用 ELF ====="
link_app 0 wjz_app_files_main files ""
link_app 1 wjz_app_notes_main notes ""
link_app 2 wjz_app_calc_main calc ""
link_app 6 wjz_app_monitor_main monitor ""
$CCX $CFLAGS -c user/store_pkg.c -o ui-build/store_pkg.o
link_app 3 wjz_app_store_main store "ui-build/store_pkg.o"

if [ -f user/settings_app.c ]; then
  echo "===== 编译 settings 用户态应用 ====="
  $CCX $CFLAGS -c user/settings_app.c -o ui-build/settings_app.o
  link_c_app 4 wjz_c_main settings "ui-build/settings_app.o"
fi

if [ -f user/browser_app.c ]; then
  echo "===== 编译 browser 用户态应用 ====="
  $CCX $CFLAGS -c user/img_decode.c -o ui-build/img_decode.o
  $CCX $CFLAGS -c user/browser_app.c -o ui-build/browser_app.o
  link_c_app 5 wjz_c_main browser "ui-build/browser_app.o ui-build/img_decode.o"
fi
if [ -f user/keyboard_app.c ]; then
  echo "===== 编译 keyboard 用户态应用 ====="
  $CCX $CFLAGS -c user/keyboard_app.c -o ui-build/keyboard_app.o
  link_c_app 7 wjz_app_keyboard_main keyboard "ui-build/keyboard_app.o"
fi
echo "build_uiapps: done"