#!/bin/bash
set -euo pipefail

# ============================================================
#  工具函数
# ============================================================
RED='\033[31m'; GREEN='\033[32m'; YELLOW='\033[33m'; CYAN='\033[36m'; BOLD='\033[1m'; NC='\033[0m'
banner() { echo -e "\n${CYAN}══════════════════════════════════════════${NC}"; echo -e "${BOLD}  $1${NC}"; echo -e "${CYAN}══════════════════════════════════════════${NC}\n"; }
info()   { echo -e "  ${CYAN}[$(date +%H:%M:%S)]${NC} $1"; }
success(){ echo -e "  ${GREEN}✓${NC} $1"; }
warn()   { echo -e "  ${YELLOW}⚠${NC} $1"; }
error()  { echo -e "  ${RED}✗${NC} $1" >&2; }

[[ $EUID -ne 0 ]] && { error "请用 sudo 运行"; exit 1; }

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
WORK_DIR="/tmp/wjzos-iso-work"
ROOTFS_DIR="$WORK_DIR/rootfs"
OUTPUT="$PROJECT_DIR/build/wjzos-$(date +%Y%m%d).iso"
OUTPUT_DIR="$(dirname "$OUTPUT")"

# 检查是否使用 wjzkernel 微内核
USE_WJZKERNEL=false
for arg in "$@"; do
    if [[ "$arg" == "--native" || "$arg" == "--wjzkernel" ]]; then
        USE_WJZKERNEL=true
    fi
done

# 环境检测
IS_MSYS=false; IS_ARCH=false
if [[ -f /etc/arch-release ]] && command -v pacman &>/dev/null; then
    IS_ARCH=true
elif [[ -n "${MSYSTEM:-}" ]] || [[ "${OSTYPE:-}" == *msys* ]] || [[ -d /c/msys64 ]]; then
    IS_MSYS=true
fi

# 下载工具
download() {
    local url="$1" dest="$2"
    if command -v curl &>/dev/null; then
        curl -fsSL --connect-timeout 15 --max-time 120 "$url" -o "$dest"
    elif command -v wget &>/dev/null; then
        wget -q --timeout=15 "$url" -O "$dest"
    else
        error "需要 curl 或 wget"; return 1
    fi
}

# ============================================================
#  Alpine Linux 下载源
# ============================================================
ALPINE_VER="3.21"
ALPINE_BASE="https://dl-cdn.alpinelinux.org/alpine/v${ALPINE_VER}/releases/x86_64/netboot"
BUSYBOX_URL="https://busybox.net/downloads/binaries/1.35.0-x86_64-linux-musl/busybox"

# ============================================================
#  获取内核 + busybox
# ============================================================
get_kernel_and_tools() {
    banner "获取引导文件"

    if $USE_WJZKERNEL; then
        # --- wjzkernel 微内核 ---
        info "使用 wjzkernel 微内核"
        if [[ -f "$PROJECT_DIR/wjzkernel/wjzkernel.elf" ]]; then
            cp "$PROJECT_DIR/wjzkernel/wjzkernel.elf" "$WORK_DIR/vmlinuz"
            success "wjzkernel 就绪"
        elif [[ -f "$PROJECT_DIR/wjzkernel/wjzkernel.bin" ]]; then
            cp "$PROJECT_DIR/wjzkernel/wjzkernel.bin" "$WORK_DIR/vmlinuz"
            success "wjzkernel.bin 就绪"
        else
            info "wjzkernel 未构建，先构建..."
            cd "$PROJECT_DIR/wjzkernel"
            make -j$(nproc)
            cd "$PROJECT_DIR"
            cp "$PROJECT_DIR/wjzkernel/wjzkernel.elf" "$WORK_DIR/vmlinuz"
            success "wjzkernel 构建并就绪"
        fi

        # wjzkernel initrd
        if [[ -f "$PROJECT_DIR/build/initrd.img" ]]; then
            cp "$PROJECT_DIR/build/initrd.img" "$WORK_DIR/initramfs.img"
            success "initrd 就绪"
        else
            info "构建 initrd..."
            bash "$PROJECT_DIR/wjzkernel/build-initrd.sh" "$WORK_DIR/initramfs.img"
            success "initrd 构建完成"
        fi
    else
        # --- Linux 内核 ---
        local kernel_ok=false
        for k in /boot/vmlinuz-linux /boot/vmlinuz-lts /boot/vmlinuz; do
            if [[ -f "$k" ]]; then
                cp "$k" "$WORK_DIR/vmlinuz"
                info "使用本地内核: $k"
                kernel_ok=true; break
            fi
        done

        if ! $kernel_ok; then
            info "本地无内核，从 Alpine Linux 下载 vmlinuz-lts..."
            download "${ALPINE_BASE}/vmlinuz-lts" "$WORK_DIR/vmlinuz"
        fi
        success "内核就绪"

        # --- busybox（用于 initramfs 和 rootfs）---
        info "下载 busybox..."
        download "$BUSYBOX_URL" "$WORK_DIR/busybox"
        chmod +x "$WORK_DIR/busybox"
        success "busybox 就绪"
    fi
}

# ============================================================
#  创建极简 initramfs
# ============================================================
create_initramfs() {
    # wjzkernel 模式下使用自己的 initrd，跳过 Linux initramfs
    if $USE_WJZKERNEL; then
        info "wjzkernel 模式: 使用内核自带 initrd"
        return
    fi

    banner "创建 initramfs"

    local IDIR="$WORK_DIR/initramfs-build"
    rm -rf "$IDIR"
    mkdir -p "$IDIR"/{bin,sbin,proc,sys,dev,newroot,mnt/cdrom}

    # 复制 busybox 并创建符号链接
    cp "$WORK_DIR/busybox" "$IDIR/bin/busybox"
    chmod +x "$IDIR/bin/busybox"
    for cmd in sh mount umount switch_root mknod sleep mkdir cat echo \
               ls modprobe insmod grep sed awk printf; do
        ln -sf busybox "$IDIR/bin/$cmd"
    done
    ln -sf ../bin/busybox "$IDIR/sbin/switch_root"

    # /init 脚本：挂载 CDROM → 挂载 squashfs → switch_root
    cat > "$IDIR/init" << 'INITSCRIPT'
#!/bin/sh
PATH=/bin:/sbin

mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev

mkdir -p /dev/pts /dev/shm
mount -t devpts devpts /dev/pts 2>/dev/null

# 等待块设备就绪
echo "[init] 等待设备就绪..."
for i in 1 2 3 4 5 6 7 8 9 10; do
    [ -b /dev/sr0 ] || [ -b /dev/cdrom ] && break
    sleep 1
done

# 挂载 CDROM
echo "[init] 挂载安装介质..."
mkdir -p /mnt/cdrom
MOUNTED=false
for dev in /dev/sr0 /dev/cdrom /dev/vdb /dev/vda; do
    [ -b "$dev" ] || continue
    mount -o ro "$dev" /mnt/cdrom 2>/dev/null && MOUNTED=true && break
done

if ! $MOUNTED; then
    echo "[init] 无法挂载安装介质，进入救援 shell"
    exec sh
fi

# 查找 squashfs
SFS=""
for f in /mnt/cdrom/wjzos.sfs /mnt/cdrom/LiveOS/squashfs.img; do
    [ -f "$f" ] && SFS="$f" && break
done

if [ -z "$SFS" ]; then
    echo "[init] 未找到系统镜像 (wjzos.sfs)"
    echo "[init] CDROM 内容:"
    ls /mnt/cdrom/ 2>/dev/null
    exec sh
fi

echo "[init] 挂载系统镜像: $SFS"
mkdir -p /newroot
mount -t squashfs -o ro "$SFS" /newroot

# 把 CDROM 绑定挂载到 newroot 里（安装脚本可能需要）
mkdir -p /newroot/media/cdrom
mount --bind /mnt/cdrom /newroot/media/cdrom 2>/dev/null

# 切换根
echo "[init] 切换到 WJZOS..."
exec switch_root /newroot /sbin/init
INITSCRIPT
    chmod +x "$IDIR/init"

    # cpio 打包
    info "打包 initramfs..."
    (cd "$IDIR" && find . | cpio -o -H newc 2>/dev/null | gzip > "$WORK_DIR/initramfs.img")
    local size=$(du -h "$WORK_DIR/initramfs.img" | cut -f1)
    success "initramfs: $size"
}

# ============================================================
#  创建根文件系统
# ============================================================
create_rootfs() {
    banner "创建根文件系统"

    info "创建目录结构..."
    mkdir -p "$ROOTFS_DIR"/{bin,sbin,dev,etc,proc,sys,tmp,run,root,mnt,media/cdrom}
    mkdir -p "$ROOTFS_DIR"/usr/{bin,lib,share,libexec}
    mkdir -p "$ROOTFS_DIR"/opt/wjzos/{config,shell,bin}
    mkdir -p "$ROOTFS_DIR"/opt/wpk/{db,keys,repos,apps}
    mkdir -p "$ROOTFS_DIR"/var/{log,tmp,cache}
    mkdir -p "$ROOTFS_DIR"/home/wjz
    mkdir -p "$ROOTFS_DIR"/etc/skel/.config/sway

    # --- busybox（rootfs 中也需要）---
    info "安装 busybox..."
    cp "$WORK_DIR/busybox" "$ROOTFS_DIR/bin/busybox"
    chmod +x "$ROOTFS_DIR/bin/busybox"
    for cmd in sh bash mount umount mkdir cat echo ls cp mv rm ln chmod chown \
               grep sed awk find xargs less more head tail wc sort uniq tr \
               ps kill sleep true false test printf date id su sudo \
               switch_root pivot_root vi clear reset uname hostname \
               dmesg df du free lsblk blkid fdisk mkfs.ext4 \
               tar gzip bzip2 xz zip unzip wget; do
        ln -sf busybox "$ROOTFS_DIR/bin/$cmd" 2>/dev/null || true
    done
    # /sbin 链接
    for cmd in switch_root pivot_root init halt poweroff reboot modprobe; do
        ln -sf ../bin/busybox "$ROOTFS_DIR/sbin/$cmd" 2>/dev/null || true
    done
    # /usr/bin 链接（某些程序从 /usr/bin 找命令）
    for cmd in sh bash cat echo ls grep awk sed clear vi less; do
        ln -sf ../../bin/busybox "$ROOTFS_DIR/usr/bin/$cmd" 2>/dev/null || true
    done
    success "busybox"

    # --- /sbin/init：WJZOS 启动入口 ---
    cat > "$ROOTFS_DIR/sbin/init" << 'SINIT'
#!/bin/sh
export PATH=/usr/bin:/usr/sbin:/bin:/sbin
export HOME=/root
export TERM=linux
export XDG_RUNTIME_DIR=/tmp/runtime-0
mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"

# 基本挂载（initramfs 已挂载大部分，这里补充）
mount -t tmpfs tmpfs /run 2>/dev/null
mount -t tmpfs tmpfs /tmp 2>/dev/null
mkdir -p /run/lock /dev/pts /dev/shm
mount -t devpts devpts /dev/pts 2>/dev/null
mount -t tmpfs tmpfs /dev/shm 2>/dev/null

# hostname
hostname wjzos-live 2>/dev/null

clear
echo ""
echo "  ╔═══════════════════════════════════════╗"
echo "  ║         WJZOS 0.1.3 Live              ║"
echo "  ╚═══════════════════════════════════════╝"
echo ""
echo "  Live 用户: wjz    密码: wjz"
echo "  root:      root   密码: wjzos"
echo ""
echo "  启动 WJZOS Shell..."
echo ""

# 如果有 systemd / OpenRC / 自研 init
for init_path in \
    /opt/wjzos/bin/wjzos-init \
    /usr/lib/systemd/systemd \
    /sbin/openrc; do
    if [ -x "$init_path" ]; then
        exec "$init_path"
    fi
done

# 如果有 sway（Wayland 合成器）
if command -v sway >/dev/null 2>&1; then
    # 创建 wjz 用户运行 sway
    export XDG_RUNTIME_DIR=/tmp/runtime-1000
    mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
    exec su -c "XDG_RUNTIME_DIR=$XDG_RUNTIME_DIR sway" wjz
fi

# 退回到 shell
echo "  未找到 WJZOS 组件，进入救援 shell"
echo "  (构建产物未安装到 ISO 中，请先运行 meson compile)"
echo ""
exec /bin/sh --login
SINIT
    chmod +x "$ROOTFS_DIR/sbin/init"

    # --- /etc 基础配置 ---
    cat > "$ROOTFS_DIR/etc/passwd" << 'EOF'
root:x:0:0:root:/root:/bin/sh
wjz:x:1000:1000:WJZOS Live User:/home/wjz:/bin/sh
EOF

    # 简单密码 shadow（wjz:wjz, root:wjzos）
    # 用 busybox 的 crypt 测试不行就用明文提示
    cat > "$ROOTFS_DIR/etc/shadow" << 'EOF'
root::::::::
wjz::::::::
EOF
    chmod 640 "$ROOTFS_DIR/etc/shadow"

    cat > "$ROOTFS_DIR/etc/group" << 'EOF'
root:x:0:
wjz:x:1000:wjz
audio:x:1001:wjz
video:x:1002:wjz
input:x:1003:wjz
tty:x:5:
EOF

    cat > "$ROOTFS_DIR/etc/fstab" << 'EOF'
proc        /proc   proc    defaults    0 0
sysfs       /sys    sysfs   defaults    0 0
devtmpfs    /dev    devtmpfs defaults   0 0
tmpfs       /tmp    tmpfs   defaults    0 0
tmpfs       /run    tmpfs   defaults    0 0
EOF

    cat > "$ROOTFS_DIR/etc/os-release" << 'EOF'
NAME="WJZOS"
VERSION="0.1.3"
ID=wjzos
ID_LIKE=arch
PRETTY_NAME="WJZOS 0.1.3"
HOME_URL="https://wjzos.org"
BUG_REPORT_URL="https://github.com/wjzos"
EOF

    cat > "$ROOTFS_DIR/etc/profile" << 'EOF'
export PATH="/usr/bin:/usr/sbin:/bin:/sbin"
export HOME=/root
export TERM=linux
[ "$(id -u)" -eq 1000 ] && export HOME=/home/wjz
alias ls='ls --color=auto'
alias ll='ls -la'
PS1='$$\033[36m$$wjzos$$\033[0m$$:$$\033[32m$$\w$$\033[0m$$\$ '
EOF

    # wjz 用户 .bashrc
    cp "$ROOTFS_DIR/etc/profile" "$ROOTFS_DIR/home/wjz/.bashrc"
    cp "$ROOTFS_DIR/etc/profile" "$ROOTFS_DIR/etc/skel/.bashrc"

    # --- 复制 WJZOS 项目文件 ---
    info "复制 WJZOS 组件..."

    # 构建产物（meson install）
    if [[ -d "$PROJECT_DIR/builddir" ]]; then
        DESTDIR="$ROOTFS_DIR" meson install -C "$PROJECT_DIR/builddir" 2>/dev/null && \
            success "构建产物已安装" || warn "构建产物安装失败（builddir 不存在或未编译）"
    else
        warn "未找到 builddir，请先执行 meson setup build && meson compile -C build"
    fi

    # 配置文件
    [[ -d "$PROJECT_DIR/config" ]] && cp -r "$PROJECT_DIR/config/"* "$ROOTFS_DIR/opt/wjzos/config/" 2>/dev/null
    [[ -f "$PROJECT_DIR/shell/style.css" ]] && cp "$PROJECT_DIR/shell/style.css" "$ROOTFS_DIR/opt/wjzos/shell/"

    cat > "$ROOTFS_DIR/opt/wjzos/config/settings.json" << 'JSON'
{
  "theme": { "mode": "dark" },
  "display": { "camera_position": "top-center" },
  "wallpaper": { "path": "", "mode": "fill" },
  "lockscreen": { "auto_lock": true }
}
JSON

    # 安装脚本
    for f in setup-base.sh configure-system.sh hw-detect.sh hw-apply.sh; do
        [[ -f "$PROJECT_DIR/base/$f" ]] && cp "$PROJECT_DIR/base/$f" "$ROOTFS_DIR/opt/wjzos/"
    done
    [[ -f "$PROJECT_DIR/android/setup-waydroid.sh" ]] && cp "$PROJECT_DIR/android/setup-waydroid.sh" "$ROOTFS_DIR/opt/wjzos/"
    [[ -f "$PROJECT_DIR/windows/setup-wine.sh" ]] && cp "$PROJECT_DIR/windows/setup-wine.sh" "$ROOTFS_DIR/opt/wjzos/"
    chmod +x "$ROOTFS_DIR"/opt/wjzos/*.sh 2>/dev/null

    # Sway 配置
    cat > "$ROOTFS_DIR/etc/skel/.config/sway/config" << 'SWAYCONF'
set $mod Mod4
font pango:Noto Sans CJK SC 11
default_border pixel 2
gaps inner 4
gaps outer 0
exec_always wjzos-shell
output * bg #08080c solid_color
input type:touchpad { tap enabled; natural_scroll enabled; pointer_accel 0.3 }
bindsym $mod+Return exec wjzos-terminal
bindsym $mod+q kill
bindsym $mod+f fullscreen toggle
SWAYCONF

    # --- Live 环境命令 ---
    cat > "$ROOTFS_DIR/usr/bin/wjzos-welcome" << 'WELCOME'
#!/bin/sh
echo ""
echo "  ╔═══════════════════════════════════════╗"
echo "  ║         WJZOS 0.1.3 Live              ║"
echo "  ╚═══════════════════════════════════════╝"
echo ""
echo "  用户: wjz / wjz     root: root / wjzos"
echo ""
echo "  快捷键:"
echo "    Super+Return     打开终端"
echo "    Super+Q          关闭窗口"
echo "    Super+F          全屏切换"
echo "    Super+Shift+E    退出桌面"
echo ""
echo "  命令:"
echo "    wjzos-welcome    显示此信息"
echo "    wjzos-hw-detect  硬件检测"
echo "    wjzos-hw-apply   安装驱动"
echo "    wjzos-install    安装到硬盘"
echo ""
WELCOME
    chmod +x "$ROOTFS_DIR/usr/bin/wjzos-welcome"

    cat > "$ROOTFS_DIR/usr/bin/wjzos-hw-detect" << 'HWDETECT'
#!/bin/sh
echo ""
echo "=== CPU ==="
cat /proc/cpuinfo 2>/dev/null | grep "model name" | head -1 || echo "未检测到"
echo ""
echo "=== 内存 ==="
free -h 2>/dev/null | head -2 || cat /proc/meminfo 2>/dev/null | head -3
echo ""
echo "=== 磁盘 ==="
lsblk -d -o NAME,SIZE,TYPE 2>/dev/null || fdisk -l 2>/dev/null | grep "^Disk"
echo ""
echo "=== 显卡 ==="
lspci 2>/dev/null | grep -iE "vga|3d|display" || echo "未检测到 (lspci 不可用)"
echo ""
echo "=== 网络 ==="
ip link show 2>/dev/null | grep -E "^[0-9]+:" | awk '{print $2}' || echo "未检测到"
echo ""
HWDETECT
    chmod +x "$ROOTFS_DIR/usr/bin/wjzos-hw-detect"

    cat > "$ROOTFS_DIR/usr/bin/wjzos-hw-apply" << 'HWAPPLY'
#!/bin/sh
echo "自动驱动安装需要完整的包管理器。"
echo "当前为 Live 精简环境，请手动安装所需驱动。"
HWAPPLY
    chmod +x "$ROOTFS_DIR/usr/bin/wjzos-hw-apply"

    cat > "$ROOTFS_DIR/usr/bin/wjzos-install" << 'INSTALLER'
#!/bin/sh
echo ""
echo "WJZOS 安装器"
echo "============"
echo ""
echo "目标磁盘 (如 /dev/sda): "
read -r DISK
echo "确认将 WJZOS 安装到 $DISK ? 所有数据将被清除！(yes/no): "
read -r CONFIRM
[ "$CONFIRM" != "yes" ] && echo "已取消" && exit 0

echo "[1/4] 分区..."
echo -e "o\nn\np\n1\n\n\nw" | fdisk "$DISK" 2>/dev/null
PART="${DISK}1"
[ ! -b "$PART" ] && PART="${DISK}p1"

echo "[2/4] 格式化..."
mkfs.ext4 -F "$PART"

echo "[3/4] 复制系统..."
mkdir -p /mnt/target
mount "$PART" /mnt/target
cp -a / /mnt/target/ 2>/dev/null
rm -f /mnt/target/media/cdrom 2>/dev/null

echo "[4/4] 安装引导..."
if command -v grub-install >/dev/null 2>&1; then
    grub-install --target=i386-pc --root-directory=/mnt/target "$DISK" 2>/dev/null
    chroot /mnt/target grub-mkconfig -o /boot/grub/grub.cfg 2>/dev/null
else
    echo "  grub-install 不可用，请手动安装引导加载程序"
fi

umount /mnt/target
echo ""
echo "安装完成！请重启并移除安装介质。"
INSTALLER
    chmod +x "$ROOTFS_DIR/usr/bin/wjzos-install"

    # 设置权限
    chown -R 1000:1000 "$ROOTFS_DIR/home/wjz" 2>/dev/null || true

    success "根文件系统创建完成"
}

# ============================================================
#  创建 squashfs
# ============================================================
create_squashfs() {
    banner "创建 SquashFS"
    mksquashfs "$ROOTFS_DIR" "$WORK_DIR/wjzos.sfs" -comp xz -b 1M -noappend 2>&1 | tail -3
    local size=$(du -h "$WORK_DIR/wjzos.sfs" | cut -f1)
    success "wjzos.sfs: $size"
}

# ============================================================
#  创建 ISO
# ============================================================
create_iso() {
    banner "创建 ISO"

    local ISO_BUILD="$WORK_DIR/iso"
    rm -rf "$ISO_BUILD"
    mkdir -p "$ISO_BUILD"/{boot/grub,EFI/BOOT}

    # 复制文件
    cp "$WORK_DIR/vmlinuz"       "$ISO_BUILD/boot/vmlinuz"
    cp "$WORK_DIR/initramfs.img" "$ISO_BUILD/boot/initramfs.img"
    cp "$WORK_DIR/wjzos.sfs"     "$ISO_BUILD/wjzos.sfs"

    # GRUB 配置
    cat > "$ISO_BUILD/boot/grub/grub.cfg" << 'GRUBCFG'
set default=0
set timeout=5

menuentry "WJZOS Live" {
    linux /boot/vmlinuz quiet loglevel=3
    initrd /boot/initramfs.img
}

menuentry "WJZOS Live (调试模式)" {
    linux /boot/vmlinuz loglevel=7
    initrd /boot/initramfs.img
}

menuentry "从硬盘启动" {
    exit
}
GRUBCFG

    # 尝试创建 GRUB EFI 引导镜像
    local HAS_GRUB=false
    if command -v grub-mkimage &>/dev/null; then
        HAS_GRUB=true
        info "创建 GRUB EFI 镜像..."

        grub-mkimage \
            -o "$ISO_BUILD/EFI/BOOT/BOOTX64.EFI" \
            -O x86_64-efi \
            -p "(cd)/boot/grub" \
            fat iso9660 part_gpt part_msdos normal boot linux \
            configfile loopback chain efi_gop efi_uga \
            ls search search_label search_fs_uuid search_fs_file \
            gfxterm gfxterm_background gfxterm_menu test all_video loadenv \
            2>/dev/null && success "EFI: BOOTX64.EFI" || { HAS_GRUB=false; warn "EFI 创建失败"; }

        grub-mkimage \
            -o "$ISO_BUILD/boot/grub/eltorito.img" \
            -O i386-pc \
            -p "(cd)/boot/grub" \
            biosdisk iso9660 part_msdos normal boot linux \
            configfile loopback chain ls search \
            2>/dev/null && success "BIOS: eltorito.img" || warn "BIOS 引导创建失败"
    fi

    # 用 xorriso 生成 ISO
    info "用 xorriso 生成 ISO..."

    if $HAS_GRUB && [[ -f "$ISO_BUILD/EFI/BOOT/BOOTX64.EFI" ]]; then
        # UEFI + BIOS 混合引导
        xorriso -as mkisofs \
            -iso-level 3 \
            -full-iso9660-filenames \
            -volid "WJZOS" \
            -output "$OUTPUT" \
            -eltorito-boot boot/grub/eltorito.img \
            -no-emul-boot \
            -boot-load-size 4 \
            -boot-info-table \
            --efi-boot EFI/BOOT/BOOTX64.EFI \
            -efi-boot-part --efi-boot-image \
            -isohybrid-gpt-basdat \
            "$ISO_BUILD" 2>&1 | tail -5
    else
        # 无 GRUB：用内核 EFI stub 引导
        warn "无 grub-mkimage，使用内核直引 UEFI"
        xorriso -as mkisofs \
            -iso-level 3 \
            -full-iso9660-filenames \
            -volid "WJZOS" \
            -output "$OUTPUT" \
            -e boot/vmlinuz \
            -no-emul-boot \
            -isohybrid-gpt-basdat \
            "$ISO_BUILD" 2>&1 | tail -5
    fi

    if [[ -f "$OUTPUT" ]]; then
        local size=$(du -h "$OUTPUT" | cut -f1)
        success "ISO: $OUTPUT ($size)"
    else
        error "ISO 生成失败"
        return 1
    fi
}

# ============================================================
#  主流程
# ============================================================
main() {
    banner "WJZOS ISO 构建"

    info "运行环境: $(
        $IS_ARCH && echo "Arch Linux" ||
        $IS_MSYS && echo "MSYS2/Git Bash" ||
        echo "其他 Linux"
    )"

    info "清理工作目录..."
    rm -rf "$WORK_DIR"
    mkdir -p "$ROOTFS_DIR" "$OUTPUT_DIR"

    get_kernel_and_tools
    create_initramfs
    create_rootfs
    create_squashfs
    create_iso

    banner "ISO 构建完成"
    echo ""
    echo "  输出: $OUTPUT"
    echo ""
    echo "  测试: qemu-system-x86_64 -m 2048 -cdrom $OUTPUT -enable-kvm"
    echo "  烧录: dd if=$OUTPUT of=/dev/sdX bs=4M"
    echo ""
}

main "$@"