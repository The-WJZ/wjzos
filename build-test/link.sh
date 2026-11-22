#!/bin/bash
# 链接出真正的 ELF64 + 扁平二进制
#
# MSYS2 里的 GNU ld / lld 都只带 PE(COFF) 后端, 链接不出 GRUB 需要的
# ELF64。这里用 zig 自带的全后端 lld (zig cc 驱动) 完成链接, 再用
# zig objcopy 转成扁平二进制。
export PATH=/mingw64/bin:/usr/bin:/bin:/e/toolchain/zig-windows-x86_64-0.13.0:$PATH
cd /e/wjzos/WJZKernel || exit 1
ZIG=/e/toolchain/zig-windows-x86_64-0.13.0/zig.exe

OBJS="boot.o font_data.o userprog.o chewing_data.o main.o klib.o mm.o sched.o \
task.o vfs.o ipc.o idt.o timer.o device.o console.o shell.o fb.o font.o cursor.o \
cpu.o usermode.o browser.o term.o heap.o chewing_port.o ime.o libc/shim.o pci.o \
net.o http.o html.o tls.o dhcp.o py.o"

for f in chewing/src/compat.o chewing/src/chewingio.o chewing/src/chewingutil.o \
         chewing/src/choice.o chewing/src/dict.o chewing/src/tree.o \
         chewing/src/bopomofo.o chewing/src/pinyin.o chewing/src/mod_aux.o \
         chewing/src/userphrase.o chewing/src/hash.o chewing/src/userphrase-hash.o \
         chewing/src/common/chewing-utf8-util.o chewing/src/common/key2pho.o \
         drivers/display.o drivers/input.o drivers/storage.o drivers/i2c.o \
         drivers/usb.o drivers/net.o; do
  OBJS="$OBJS $f"
done

echo "===== link ($(echo $OBJS | wc -w) objects) ====="
$ZIG cc -target x86_64-freestanding -nostdlib -fno-stack-protector \
    -Wl,-T,linker.ld -Wl,--gc-sections -Wl,-e,_start \
    -o WJZKernel.elf $OBJS 2>&1 | head -40
rc=${PIPESTATUS[0]}
echo "link rc=$rc"
if [ $rc -eq 0 ]; then
  $ZIG objcopy -O binary WJZKernel.elf WJZKernel.bin 2>&1 | head -10
  echo "objcopy rc=$?"
  ls -la WJZKernel.elf WJZKernel.bin
  echo "--- ELF 头 ---"
  od -An -tx1 -N8 WJZKernel.elf
fi
