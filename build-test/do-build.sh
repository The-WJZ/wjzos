#!/bin/bash
# 一次性重建: 内核(含 Rust 商店) -> initrd -> 混合 ISO
set -o pipefail
LOG=/e/wjzos/build-test/build-all.log
: > "$LOG"
cd /e/wjzos || exit 1

echo "===== 1/3 kernel =====" | tee -a "$LOG"
bash build-test/kernel.sh >> "$LOG" 2>&1
echo "kernel rc=$?" | tee -a "$LOG"

echo "===== 2/3 initrd =====" | tee -a "$LOG"
bash build-test/mkinitrd.sh >> "$LOG" 2>&1
echo "initrd rc=$?" | tee -a "$LOG"

echo "===== 3/3 iso =====" | tee -a "$LOG"
bash build-test/mkhybrid.sh >> "$LOG" 2>&1
echo "iso rc=$?" | tee -a "$LOG"

# 发布名刷新: mkhybrid 每次重写 wjzos-hybrid.iso (换 inode),
# 旧硬链接会一直指着上一版 —— 所以每次构建后重建链接。
#   build-test/wjzos-0.1.7.iso  给 /api/latest 的下载地址
#   build-test/wjzos.iso        固定最新地址
#   site/ 下两个入口            官网下载按钮
refresh_link() {
    rm -f "$2"
    ln "$1" "$2" 2>/dev/null || cp "$1" "$2"
}
VER=$(cat /e/wjzos/build-test/version.txt | tr -d "\r\n")
refresh_link /e/wjzos/build-test/wjzos-hybrid.iso "/e/wjzos/build-test/wjzos-$VER.iso"
refresh_link /e/wjzos/build-test/wjzos-hybrid.iso /e/wjzos/build-test/wjzos.iso
refresh_link /e/wjzos/build-test/wjzos-hybrid.iso /e/wjzos/site/wjzos.iso
refresh_link /e/wjzos/build-test/wjzos-hybrid.iso "/e/wjzos/site/download/wjzos-$VER.iso"
# A/B 自更新小包: 服务器 /api/latest 直接给这两个文件的地址和 SHA256
cp -f /e/wjzos/WJZKernel/WJZKernel.elf /e/wjzos/build-test/wjzos-kernel.elf
cp -f /e/wjzos/build-test/initrd.cpio /e/wjzos/build-test/wjzos-initrd.cpio
echo "publish links rc=$?" | tee -a "$LOG"

echo "DONE" | tee -a "$LOG"
