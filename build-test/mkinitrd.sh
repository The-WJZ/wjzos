#!/bin/bash
# mkinitrd.sh — 给 WJZKernel 打一个它自己认识的 initrd
#
# 内核只认**未压缩**的 cpio newc (initrd.c 里没有 inflate), 所以这里不 gzip。
# 这台机器上也没有 cpio 命令, 打包交给 mkinitrd_cpio.py。
#
# 产物:
#   build-test/initrd.cpio
#      /bin/hello.elf    环 3 程序 (链接到 0x8000400000)
#      /etc/welcome.txt  文本文件, 验证普通文件也能解出来
#
# 用法: bash build-test/mkinitrd.sh

set -e
export PATH=/mingw64/bin:/clang64/bin:/usr/bin:/bin:$PATH
cd /e/wjzos/build-test || exit 1

CCX="clang --target=x86_64-unknown-elf"
ROOT=initrd-root

echo "===== 1/3 编译用户态程序 ====="
rm -rf "$ROOT"
mkdir -p "$ROOT/bin" "$ROOT/etc" "$ROOT/pkg"

$CCX -ffreestanding -nostdlib -O2 -fno-pic -fno-stack-protector -mcmodel=large \
     -fuse-ld=lld \
     -Wl,-T,user/user.ld -Wl,-e,_start -Wl,--build-id=none \
     -o "$ROOT/bin/hello.elf" user/hello.c

# syscall 边界测试: 专门给内核塞非法用户指针, 看它拦不拦 (run /bin/badptr.elf)
$CCX -ffreestanding -nostdlib -O2 -fno-pic -fno-stack-protector -mcmodel=large \
     -fuse-ld=lld \
     -Wl,-T,user/user.ld -Wl,-e,_start -Wl,--build-id=none \
     -o "$ROOT/bin/badptr.elf" user/badptr.c

# 仓库里的包: pkg install 会把它们写到磁盘 /mnt/apps
$CCX -ffreestanding -nostdlib -O2 -fno-pic -fno-stack-protector -mcmodel=large \
     -fuse-ld=lld \
     -Wl,-T,user/user.ld -Wl,-e,_start -Wl,--build-id=none \
     -o "$ROOT/pkg/sysinfo.elf" user/sysinfo.c
cp "$ROOT/bin/hello.elf" "$ROOT/pkg/hello.elf"

# 虚拟机面板: 内核里没有 vm 命令, 只能 pkg install vm 再 pkg run vm
$CCX -ffreestanding -nostdlib -O2 -fno-pic -fno-stack-protector -mcmodel=large \
     -fuse-ld=lld \
     -Wl,-T,user/user.ld -Wl,-e,_start -Wl,--build-id=none \
     -o "$ROOT/pkg/vm.elf" user/vm.c

cat > "$ROOT/pkg/index" <<'IDX'
hello   环3 打招呼程序
sysinfo 磁盘安装演示 (syscall TIME/pid)
vm      虚拟机面板: CPUID 侦测 hypervisor / 后端, 读数 /etc/welcome.txt
IDX


echo "  readelf 里的入口点 (内核要求 >= 0x8000000000):"
readelf -h "$ROOT/bin/hello.elf" | grep -E "Entry point|Type:" || true
echo "  程序头:"
readelf -l "$ROOT/bin/hello.elf" | grep -E "LOAD" || true

printf 'WJZOS initrd 里的第一个文本文件。\n能 cat 出来就说明 cpio 解包正常。\n' \
    > "$ROOT/etc/welcome.txt"


# 长文件: 用来量终端滚动/刷新到底还卡不卡 (600 行 ≈ 15 次整屏滚动以上)
# newline="" 很重要: Windows 上的 Python 文本模式会把 \n 写成 \r\n,
# 那样 cat 出来每行末尾都会多一个 \xd 转义
python - "$ROOT/etc/big.txt" <<'PY'
import sys
with open(sys.argv[1], "w", newline="") as f:
    for i in range(1, 601):
        f.write("line %03d  the quick brown fox jumps over the lazy dog\n" % i)
PY

# 顺便验证 "python <文件>" 能从 initrd 里读脚本 (MiniPy 支持的语法)
cat > "$ROOT/etc/hello.py" <<'PY'
print("mini python from initrd")
print(sum(range(1, 101)))
PY

# 设置页 (settings 命令) 的默认配置。键名与桌面端 desktop/crates/wjz-settings 一致,
# 值是选项序号 (0 起)。ramfs 里改完重启会回到这份默认值; 挂上 ext2 后
# 内核会把改动镜像到 /mnt/settings.conf, 下次启动优先读那份。
cat > "$ROOT/etc/settings.conf" <<'CONF'
# WJZOS settings — 键名与 desktop/crates/wjz-settings 对齐
start_mode=0
boot_log=1
selftest=1
crash_mode=0
resolution=0
bpp=0
ui_scale=0
cursor_size=1
theme=0
anim=1
bg_alpha=1
layout=0
touch_abs=1
CONF

# 账户: 名字:sha256(密码)的十六进制:uid。哈希为空 = 免登录 (默认就是这样,
# 开机直接进 shell)。用 `passwd` 改密码后, 内核会镜像到 /mnt/passwd,
# 下次开机优先读那份, 那时就会出现登录页。
cat > "$ROOT/etc/passwd" <<'PASSWD'
# name:sha256(password):uid   (empty hash = no login prompt)
wjz::0
PASSWD

echo "===== 2/3 打包 cpio newc (不压缩) ====="
python mkinitrd_cpio.py "$ROOT" initrd.cpio

echo "===== 3/3 完成 ====="
ls -la initrd.cpio
