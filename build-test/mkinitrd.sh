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
mkdir -p "$ROOT/bin" "$ROOT/etc" "$ROOT/pkg" "$ROOT/pkg/ui"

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

# Linux ABI 冒烟测试 (static-pie, 无解释器)
if [ -f hello-linux.elf ]; then cp -f hello-linux.elf "$ROOT/bin/hello-linux.elf"; fi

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

# 完整 CPython 3.15.3 (musl static-pie) + 标准库 zip
mkdir -p "$ROOT/python/lib/python3.15/lib-dynload"
: > "$ROOT/python/lib/python3.15/lib-dynload/README.txt"
cp -f pyassets/python "$ROOT/python/python"
cp -f pyassets/python315.zip "$ROOT/python/lib/python315.zip"
chmod +x "$ROOT/python/python" 2>/dev/null || true
ls -la "$ROOT/python/python" "$ROOT/python/lib/python315.zip"

# python <文件> 的真实 CPython 演示脚本
cat > "$ROOT/etc/hello.py" <<'PY'
import sys, platform, json, math, hashlib
print("Hello from CPython", sys.version.split()[0], "on WJZOS")
print("platform:", sys.platform, platform.machine())
print("sum(1..100) =", sum(range(101)))
print("sqrt(2) =", round(math.sqrt(2), 12))
print("json:", json.dumps({"os": "WJZOS", "python": sys.version.split()[0], "ok": True}))
print("sha256('wjzos') =", hashlib.sha256(b"wjzos").hexdigest())
print("中文输出正常：你好，WJZOS！")
PY

# 设置页 (settings 命令) 的默认配置。键名与桌面端 desktop/crates/wjz-settings 一致,
# 值是选项序号 (0 起)。ramfs 里改完重启会回到这份默认值; 挂上 ext2 后
# 内核会把改动镜像到 /mnt/settings.conf, 下次启动优先读那份。
cat > "$ROOT/etc/settings.conf" <<'CONF'
# WJZOS settings — 键名与 desktop/crates/wjz-settings 对齐
start_mode=0
boot_log=0
selftest=0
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


# 7-Zip 25.01 (7zz, static PIE; IRELATIVE→RELATIVE 重打) + 样本与许可文本
mkdir -p "$ROOT/bin" "$ROOT/etc/sample" "$ROOT/licenses"
cp -f assets/7zip/7zz "$ROOT/bin/7zz"
# QuickJS 单线程脚本引擎（2026-06-04, musl static-pie, 已关 os.Worker；不是 Node.js）
if [ -f /e/wjzos/worklines/node/engines/quickjs/out/quickjs ]; then
  cp -f /e/wjzos/worklines/node/engines/quickjs/out/quickjs "$ROOT/bin/quickjs"
  echo "initrd: 已放入 /bin/quickjs ($(stat -c %s "$ROOT/bin/quickjs") bytes)"
fi
if [ -f assets/quickjs/hello.js ]; then cp -f assets/quickjs/hello.js "$ROOT/etc/hello.js"; fi
if [ -f assets/quickjs/nodeshim.js ]; then cp -f assets/quickjs/nodeshim.js "$ROOT/etc/nodeshim.js"; fi
cp -f assets/7zip/a.txt assets/7zip/b.txt assets/7zip/blob.bin "$ROOT/etc/sample/"
cp -f assets/7zip/cmp7z.py "$ROOT/etc/cmp7z.py"
cp -f licenses/*.txt "$ROOT/licenses/" 2>/dev/null || true
cp -f licenses/README.md "$ROOT/licenses/" 2>/dev/null || true

# 独立用户态 GUI 应用：设置 / 应用商店是系统内置，其余全部由应用商店服务器分发
bash build_uiapps.sh
cp -f ui-build/settings.elf ui-build/store.elf "$ROOT/pkg/ui/"
mkdir -p wwwroot/store
cp -f ui-build/files.elf ui-build/notes.elf ui-build/calc.elf ui-build/browser.elf ui-build/monitor.elf ui-build/keyboard.elf wwwroot/store/
cp -f "$ROOT/pkg/sysinfo.elf" "$ROOT/pkg/hello.elf" "$ROOT/pkg/vm.elf" wwwroot/store/
echo "===== 2/3 打包 cpio newc (不压缩) ====="
python mkinitrd_cpio.py "$ROOT" initrd.cpio

echo "===== 3/3 完成 ====="
ls -la initrd.cpio
