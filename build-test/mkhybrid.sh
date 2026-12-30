#!/bin/bash
# mkhybrid.sh — 生成既能 BIOS/UEFI 从光盘启动、又能 dd 到 U 盘启动的混合 ISO
#
# 为什么不再用 mkiso.sh 的 "模板 replay" 做法:
#   模板 wjzos-new.iso 只有 El Torito 光盘引导项, 没有 MBR/GPT 分区表。dd 到
#   U 盘后固件根本看不到可引导设备 —— 这就是真机 "UEFI 启动不了" 的根因。
#
# 这里的做法 (等价于 grub-mkrescue, 本机没有 grub-mkrescue 所以手工拼):
#   1. iso-tree/   = ISO 内容 (从模板抽出来的 GRUB 模块树 + 字体) + 内核 + initrd + grub.cfg
#   2. esp-tree/   = EFI 系统分区内容: EFI/BOOT/BOOTX64.EFI (从模板 efi.img 抽出)
#                    + boot/grub/x86_64-efi/*.mod + esp-grub.cfg → 作为 /boot/grub/grub.cfg
#   3. mkfat.py 把 esp-tree 打成 FAT16 镜像 esp.img
#   4. xorriso: ISO9660 从 LBA 16 开始 (--partition_offset 16, 固件才能在 32KB 处读到卷描述符),
#      System Area 放 boot_hybrid.img 作 MBR; 分区 1 = ISO 数据(0xcd), 分区 2 = ESP(0xef);
#      同时 El Torito 目录里保留 BIOS(eltorito.img) + EFI(esp.img) 两个光盘引导项
#
#   注: 本 ISO 没有 GPT。grub-mkrescue / Ubuntu 官方 ISO 的产物同样只有这两个 MBR 分区,
#   固件从 U 盘起 UEFI 时实际走的是 El Torito 那个 EFI 条目 (EDK2 探测顺序 GPT -> El Torito
#   -> MBR, 命中即停), 0xef 分区只是给"把 ESP 拷进 ISO 文件系统"那类工具用的。
#
# 产物: build-test/wjzos-hybrid.iso
# 用法: bash build-test/mkhybrid.sh            (先跑 kernel.sh + mkinitrd.sh)

set -e
cd /e/wjzos/build-test || exit 1

KERNEL=/e/wjzos/WJZKernel/WJZKernel.elf
PY=/e/toolchain/msys64/clang64/bin/python
OUT=${1:-wjzos-hybrid.iso}
ESP_MB=4     # ESP 内容 2.9MB; 4MB 的 FAT16 簇数 >4085, 刚好够用
VOLID=WJZOS

echo "[0/3] 检查/补齐构建输入"
"$PY" mkprep.py || { echo "构建输入准备失败"; exit 1; }

for f in "$KERNEL" initrd.cpio grub.cfg menu.cfg esp-grub.cfg mkfat.py boot_hybrid.img \
         iso-tree/boot/grub/i386-pc/eltorito.img \
         esp-tree/EFI/BOOT/BOOTX64.EFI \
         esp-tree/boot/grub/x86_64-efi/normal.mod; do
  [ -e "$f" ] || { echo "缺少 $f"; exit 1; }
done

echo "[1/3] 填 ISO 目录树"
cp -f "$KERNEL"      iso-tree/boot/WJZKernel.elf
cp -f initrd.cpio    iso-tree/boot/initrd.cpio
cp -f grub.cfg       iso-tree/boot/grub/grub.cfg
cp -f menu.cfg       iso-tree/boot/grub/menu.cfg
# 随 ISO 附带第三方许可文本（/licenses/）
if [ -d licenses ]; then
  mkdir -p iso-tree/licenses
  cp -f licenses/* iso-tree/licenses/ 2>/dev/null || true
fi
# A/B 槽: 固定 8MB 内核 + 4MB initrd, 更新时原地覆写; slot 文件 1 字节
"$PY" mkslots.py

echo "[2/3] 生成 ESP (FAT16, ${ESP_MB}MB)"
cp -f esp-grub.cfg   esp-tree/boot/grub/grub.cfg
"$PY" mkfat.py esp.img "$ESP_MB" esp-tree
cp -f esp.img iso-tree/efi.img

echo "[3/3] xorriso 打混合 ISO"
rm -f "$OUT"
# --grub2-mbr boot_hybrid.img: 让 MBR 里放 GRUB 的 boot_hybrid 代码, 这样 BIOS 从 U 盘启动时
#   能按 xorriso 写在 0x1b0 处的 LBA 把 El Torito 引导镜像 (eltorito.img) 读进来 (来自 Debian
#   grub-pc-bin 2.06 的 /usr/lib/grub/i386-pc/boot_hybrid.img)
#   --efi-boot /efi.img  等价于 -eltorito-alt-boot + -e /efi.img + -no-emul-boot + -eltorito-alt-boot,
#   即在 El Torito 目录里追加一个 EFI 条目 (手册: 这就是 grub-mkrescue 让 GRUB2 救援光盘
#   获得 EFI 可启动性的做法)。注意不能直接写 -e: -e 只会改写"当前"目录条目, 会把 -b 的 BIOS
#   条目覆盖掉 (本机 xorriso 1.5.8 实测如此)。
xorriso -as mkisofs -r -V "$VOLID" -J -joliet-long -l -iso-level 3 \
    -partition_offset 16 --grub2-mbr boot_hybrid.img --protective-msdos-label \
    -b /boot/grub/i386-pc/eltorito.img -no-emul-boot -boot-load-size 4 -boot-info-table \
    --grub2-boot-info \
    --efi-boot /efi.img \
    -append_partition 2 0xef esp.img \
    -o "$OUT" iso-tree 2>&1 | grep -Ev '% done|^xorriso : (UPDATE|WARNING|NOTE) : (Re-?loading|libburn|libisofs|isohybrid|Setting|Writing|Inserted|Scanning|Loaded|Using|Exporting|IsoLinux|El Torito|Removed|Found|files added|Added to|Thank you|ISO image|Written|EFI boot equipment|will emerge|prepare a USB)' | tail -15

echo "--- 校验 ---"
"$PY" isoparts.py "$OUT"
BOOTREP=$(xorriso -indev "$OUT" -report_el_torito as_mkisofs 2>&1 || true)
echo "El Torito 目录条目:"
echo "$BOOTREP" | grep -E "^-[be] +'" || true
# 这里必须真的断言: xorriso 对 El Torito 目录条目是"改写当前条目"语义, 少一个
# -eltorito-alt-boot/--efi-boot 就会把前一个条目覆盖掉 (本机 1.5.8 踩过)。
echo "$BOOTREP" | grep -q "^-b '" || { echo "!! El Torito 里没有 BIOS 条目 (-b) 丢失了"; exit 1; }
echo "$BOOTREP" | grep -q "^-e '" || { echo "!! El Torito 里没有 EFI 条目 (-e) 丢失了"; exit 1; }
echo "OK: BIOS + EFI 两个 El Torito 条目都在"
ls -la "$OUT"
