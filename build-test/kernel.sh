#!/bin/bash
# 全量重编内核 (clang ELF 目标文件) + 用 zig lld 链接
# 用法: bash build-test/kernel.sh [clean]
export PATH=/mingw64/bin:/usr/bin:/bin:/e/toolchain/zig-windows-x86_64-0.13.0:$PATH
cd /e/wjzos/WJZKernel || exit 1

CCX="clang --target=x86_64-unknown-elf"
ZIG=/e/toolchain/zig-windows-x86_64-0.13.0/zig.exe

if [ "${1:-}" = "clean" ]; then
  echo "===== make clean ====="
  make clean >/dev/null 2>&1
fi

echo "===== 编译 (clang --target=x86_64-unknown-elf) ====="
make -j4 \
  CC="$CCX" \
  AS="$CCX" \
  LD="true" \
  OBJCOPY="true" 2>&1 | grep -E "error|Error|警告|warning: unused" | head -20
echo "compile rc=${PIPESTATUS[0]}"
echo "目标文件数: $(ls *.o drivers/*.o chewing/src/*.o chewing/src/common/*.o 2>/dev/null | wc -l)"

echo "===== 应用商店 (Rust) ====="
RS_LIB=/e/wjzos/WJZKernel/ruststore/target/x86_64-unknown-none/release/libwjzstore.a
if [ -x /mingw64/bin/cargo.exe ]; then
  ( export RUSTC_BOOTSTRAP=1
    cd /e/wjzos/WJZKernel/ruststore || exit 1
    cargo build --release --target x86_64-unknown-none \
      -Z build-std=core,compiler_builtins 2>&1 | tail -12
    rrc=${PIPESTATUS[0]}
    echo "rust rc=$rrc"
    [ $rrc -eq 0 ] || exit 1 )
else
  echo "没有 cargo, 跳过商店模块"
fi
if [ -f "$RS_LIB" ]; then
  echo "ruststore: $(ls -la $RS_LIB | awk '{print $5}') bytes"
else
  echo "!! 没有 $RS_LIB —— 商店命令会退化成一句提示"
  RS_LIB=""
fi

echo "===== 链接 ====="
OBJS="boot.o font_data.o userprog.o chewing_data.o main.o klib.o mm.o sched.o \
task.o vfs.o ipc.o idt.o timer.o device.o console.o shell.o click.o fb.o font.o cursor.o \
cpu.o usermode.o term.o settings_core.o account.o heap.o snap.o chewing_port.o ime.o libc/shim.o pci.o \
dialog.o bootanim.o sha256.o desktop.o gui.o \
net.o http.o html.o tls.o tls_x509.o dhcp.o py.o initrd.o virtio_blk.o ext2.o iso9660.o bootslot.o store.o linux_abi.o"
for f in chewing/src/*.o chewing/src/common/*.o drivers/*.o; do
  case "$f" in
    *compat*|*chewingio*|*chewingutil*|*choice*|*dict*|*tree*|*bopomofo*|*pinyin*|*mod_aux*|*userphrase*|*hash*|*utf8*|*key2pho*) OBJS="$OBJS $f" ;;
    drivers/*) OBJS="$OBJS $f" ;;
  esac
done

$ZIG cc -target x86_64-freestanding -nostdlib \
    -Wl,-T,linker.ld -Wl,--gc-sections -Wl,-e,_start \
    -o WJZKernel.elf $OBJS $RS_LIB 2>&1 | head -30
rc=${PIPESTATUS[0]}
echo "link rc=$rc"

if [ $rc -eq 0 ]; then
  $ZIG objcopy -O binary WJZKernel.elf WJZKernel.bin
  echo "objcopy rc=$?"
  ls -la WJZKernel.elf WJZKernel.bin
  echo "--- ELF magic ---"
  od -An -tx1 -N8 WJZKernel.elf
  echo "--- 段表 ---"
  $ZIG objdump -h WJZKernel.elf 2>/dev/null | head -18
fi
