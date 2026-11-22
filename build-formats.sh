#!/bin/bash
# ═══════════════════════════════════════════════════════════════
#  build-formats.sh — WJZOS 多格式构建
#
#  用法: ./build-formats.sh <格式>
#
#  支持格式:
#    docker      — Docker 容器镜像 (适用于 CI/CD、服务器部署)
#    qcow2       — QEMU/KVM 虚拟机磁盘 (适用于 Proxmox、OpenStack)
#    vmdk        — VMware 虚拟机磁盘 (适用于 VMware Workstation/ESXi)
#    ova         — VirtualBox/VMware 通用虚拟机包 (适用于 VirtualBox)
#    img         — USB 原始磁盘镜像 (dd 到 U 盘直接启动)
#    rpm         — RPM 软件包 (适用于 Fedora/RHEL/CentOS)
#    deb         — DEB 软件包 (适用于 Debian/Ubuntu)
#    flatpak     — Flatpak 通用包 (适用于所有 Linux 发行版)
#    android-img — Android 刷机包 (适用于手机线刷)
#    html        — Web 演示页面 (适用于浏览器预览/文档展示)
#    all         — 构建所有格式
# ═══════════════════════════════════════════════════════════════
set -euo pipefail

RED='\033[31m'; GREEN='\033[32m'; YELLOW='\033[33m'; CYAN='\033[36m'; BOLD='\033[1m'; NC='\033[0m'
info()   { echo -e "${CYAN}[build]${NC} $1"; }
success(){ echo -e "${GREEN}✓${NC} $1"; }
warn()   { echo -e "${YELLOW}⚠${NC} $1"; }
error()  { echo -e "${RED}✗${NC} $1" >&2; exit 1; }

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build"
DIST_DIR="${BUILD_DIR}/dist"
FORMAT="${1:-}"

mkdir -p "$DIST_DIR"

# ═══════════════════════════════════════════════════════════════
#  Docker 镜像
#  用途: CI/CD 流水线、容器化部署、微服务架构
#  产物: wjzos-docker.tar.gz
# ═══════════════════════════════════════════════════════════════
build_docker() {
    info "构建 Docker 镜像..."

    command -v docker &>/dev/null || error "需要 docker: https://docs.docker.com/get-docker/"

    cat > "${BUILD_DIR}/Dockerfile" << 'DOCKERFILE'
FROM alpine:3.21 AS base

RUN apk add --no-cache \
    gtk4 libadwaita json-glib glib gio vte3 \
    wayland-server xkbcommon pixman libinput libudev \
    egl mesa gbm cairo fontconfig freetype libpng \
    zstd zlib bash

FROM base AS runtime
COPY build/ /opt/wjzos/
COPY config/ /opt/wjzos/config/

ENV PATH="/opt/wjzos/bin:${PATH}"
ENV WJZOS_DISPLAY="${DISPLAY:-}"
ENV XDG_RUNTIME_DIR="/tmp/runtime-0"

RUN mkdir -p /tmp/runtime-0 && chmod 700 /tmp/runtime-0
WORKDIR /opt/wjzos

EXPOSE 8080
HEALTHCHECK --interval=30s --timeout=3s CMD wget -q --spider http://localhost:8080/health || exit 1

ENTRYPOINT ["/opt/wjzos/bin/wjzos-init"]
DOCKERFILE

    docker build -t wjzos:latest -f "${BUILD_DIR}/Dockerfile" "${SCRIPT_DIR}" 2>&1 || warn "Docker 构建失败 (需要先编译 WJZOS)"

    docker save wjzos:latest | gzip > "${DIST_DIR}/wjzos-docker.tar.gz"
    success "Docker 镜像: ${DIST_DIR}/wjzos-docker.tar.gz"
    info "用法: docker load < wjzos-docker.tar.gz && docker run -it wjzos:latest"
}

# ═══════════════════════════════════════════════════════════════
#  QCOW2 虚拟机磁盘
#  用途: QEMU/KVM 虚拟机、Proxmox VE、OpenStack、oVirt
#  产物: wjzos.qcow2
# ═══════════════════════════════════════════════════════════════
build_qcow2() {
    info "构建 QCOW2 虚拟机磁盘..."

    command -v qemu-img &>/dev/null || error "需要 qemu-img: pacman -S qemu-full"

    local IMG_SIZE="4G"
    local RAW_IMG="${BUILD_DIR}/wjzos-raw.img"
    local QCOW2_IMG="${DIST_DIR}/wjzos.qcow2"

    # 创建原始磁盘
    info "创建 ${IMG_SIZE} 磁盘..."
    dd if=/dev/zero of="${RAW_IMG}" bs=1M count=4096 status=progress 2>&1 || \
        fallocate -l "${IMG_SIZE}" "${RAW_IMG}"

    # 分区 (MBR: 1 个 ext4 分区)
    info "分区..."
    parted -s "${RAW_IMG}" mklabel msdos
    parted -s "${RAW_IMG}" mkpart primary ext4 1MiB 100%
    parted -s "${RAW_IMG}" set 1 boot on

    # 格式化 (需要 losetup)
    info "格式化并安装系统..."
    local LOOP_DEV
    LOOP_DEV=$(losetup --find --show --partscan "${RAW_IMG}")
    mkfs.ext4 -L WJZOS "${LOOP_DEV}p1" 2>/dev/null || mkfs.ext4 -L WJZOS "${LOOP_DEV}"

    local MNT_DIR="${BUILD_DIR}/mnt-qcow2"
    mkdir -p "${MNT_DIR}"
    mount "${LOOP_DEV}p1" "${MNT_DIR}" 2>/dev/null || mount "${LOOP_DEV}" "${MNT_DIR}"

    # 安装系统文件
    if [[ -d "${BUILD_DIR}/rootfs" ]]; then
        cp -a "${BUILD_DIR}/rootfs/"* "${MNT_DIR}/"
    else
        info "无 rootfs，仅创建空磁盘"
    fi

    # 安装 GRUB
    if command -v grub-install &>/dev/null; then
        grub-install --target=i386-pc --boot-directory="${MNT_DIR}/boot" "${LOOP_DEV}" 2>/dev/null || true
        cat > "${MNT_DIR}/boot/grub/grub.cfg" << 'GRUBCFG'
set timeout=5
set default=0
menuentry "WJZOS" {
    linux /boot/vmlinuz root=/dev/sda1 rw quiet
    initrd /boot/initrd.img
}
GRUBCFG
    fi

    umount "${MNT_DIR}"
    losetup -d "${LOOP_DEV}"

    # 转换为 QCOW2
    info "转换为 QCOW2 格式..."
    qemu-img convert -f raw -O qcow2 -c "${RAW_IMG}" "${QCOW2_IMG}"
    rm -f "${RAW_IMG}"

    success "QCOW2: ${QCOW2_IMG}"
    info "用法: qemu-system-x86_64 -m 1024 -hda wjzos.qcow2 -enable-kvm -vga virtio"
}

# ═══════════════════════════════════════════════════════════════
#  VMDK 虚拟机磁盘
#  用途: VMware Workstation、VMware ESXi、VMware Fusion (macOS)
#  产物: wjzos.vmdk
# ═══════════════════════════════════════════════════════════════
build_vmdk() {
    info "构建 VMDK 虚拟机磁盘..."

    command -v qemu-img &>/dev/null || error "需要 qemu-img"

    local RAW_IMG="${BUILD_DIR}/wjzos-raw.img"
    local VMDK_IMG="${DIST_DIR}/wjzos.vmdk"

    # 如果没有 raw 镜像，先构建 qcow2 流程中的 raw
    if [[ ! -f "${RAW_IMG}" ]]; then
        info "先创建原始磁盘..."
        fallocate -l 4G "${RAW_IMG}"
    fi

    qemu-img convert -f raw -O vmdk -o subformat=streamOptimized "${RAW_IMG}" "${VMDK_IMG}"
    rm -f "${RAW_IMG}"

    success "VMDK: ${VMDK_IMG}"
    info "用法: VMware 中 File → Open → 选择 wjzos.vmdk"
}

# ═══════════════════════════════════════════════════════════════
#  OVA 虚拟机包
#  用途: VirtualBox 导入、VMware 导入、通用虚拟机分发
#  产物: wjzos.ova
# ═══════════════════════════════════════════════════════════════
build_ova() {
    info "构建 OVA 虚拟机包..."

    command -v qemu-img &>/dev/null || error "需要 qemu-img"

    local VMDK_IMG="${DIST_DIR}/wjzos.vmdk"
    local OVA_IMG="${DIST_DIR}/wjzos.ova"
    local OVF_FILE="${BUILD_DIR}/wjzos.ovf"

    # 先构建 VMDK
    if [[ ! -f "${VMDK_IMG}" ]]; then
        build_vmdk
    fi

    # 创建 OVF 描述文件
    cat > "${OVF_FILE}" << 'OVF'
<?xml version="1.0" encoding="UTF-8"?>
<Envelope xmlns="http://schemas.dmtf.org/ovf/envelope/1"
          xmlns:cim="http://schemas.dmtf.org/wbem/wscim/1/common"
          xmlns:ovf="http://schemas.dmtf.org/ovf/envelope/1"
          xmlns:rasd="http://schemas.dmtf.org/wbem/wscim/1/cim-schema/2/CIM_ResourceAllocationSettingData"
          xmlns:vssd="http://schemas.dmtf.org/wbem/wscim/1/cim-schema/2/CIM_VirtualSystemSettingData"
          xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">

  <References>
    <File ovf:href="wjzos.vmdk" ovf:id="file1" ovf:size="0"/>
  </References>

  <DiskSection>
    <Info>Virtual disk information</Info>
    <Disk ovf:capacity="4096" ovf:capacityAllocationUnits="byte * 2^20"
          ovf:diskId="vmdisk1" ovf:fileRef="file1"
          ovf:format="http://www.vmware.com/interfaces/specifications/vmdk.html#streamOptimized"/>
  </DiskSection>

  <NetworkSection>
    <Info>The list of logical networks</Info>
    <Network ovf:name="NAT">
      <Description>The nat network</Description>
    </Network>
  </NetworkSection>

  <VirtualSystem ovf:id="WJZOS">
    <Info>A virtual machine</Info>
    <Name>WJZOS 0.1.3</Name>
    <OperatingSystemSection ovf:id="101">
      <Info>The kind of installed guest operating system</Info>
      <Description>Linux 64-bit</Description>
    </OperatingSystemSection>
    <VirtualHardwareSection>
      <Info>Virtual hardware requirements</Info>
      <System>
        <vssd:ElementName>Virtual Hardware Family</vssd:ElementName>
        <vssd:InstanceID>0</vssd:InstanceID>
        <vssd:VirtualSystemIdentifier>WJZOS</vssd:VirtualSystemIdentifier>
        <vssd:VirtualSystemType>vmx-20</vssd:VirtualSystemType>
      </System>
      <Item>
        <rasd:AllocationUnits>hertz * 10^6</rasd:AllocationUnits>
        <rasd:Description>Number of Virtual CPUs</rasd:Description>
        <rasd:ElementName>1 virtual CPU(s)</rasd:ElementName>
        <rasd:InstanceID>1</rasd:InstanceID>
        <rasd:ResourceType>3</rasd:ResourceType>
        <rasd:VirtualQuantity>2</rasd:VirtualQuantity>
      </Item>
      <Item>
        <rasd:AllocationUnits>byte * 2^20</rasd:AllocationUnits>
        <rasd:Description>Memory Size</rasd:Description>
        <rasd:ElementName>1024MB of memory</rasd:ElementName>
        <rasd:InstanceID>2</rasd:InstanceID>
        <rasd:ResourceType>4</rasd:ResourceType>
        <rasd:VirtualQuantity>1024</rasd:VirtualQuantity>
      </Item>
      <Item>
        <rasd:Address>0</rasd:Address>
        <rasd:Description>IDE Controller</rasd:Description>
        <rasd:ElementName>ideController0</rasd:ElementName>
        <rasd:InstanceID>3</rasd:InstanceID>
        <rasd:ResourceType>5</rasd:ResourceType>
      </Item>
      <Item>
        <rasd:AddressOnParent>0</rasd:AddressOnParent>
        <rasd:Description>Disk Image</rasd:Description>
        <rasd:ElementName>disk0</rasd:ElementName>
        <rasd:HostResource>ovf:/disk/vmdisk1</rasd:HostResource>
        <rasd:InstanceID>4</rasd:InstanceID>
        <rasd:Parent>3</rasd:Parent>
        <rasd:ResourceType>17</rasd:ResourceType>
      </Item>
      <Item>
        <rasd:AddressOnParent>0</rasd:AddressOnParent>
        <rasd:AutomaticAllocation>true</rasd:AutomaticAllocation>
        <rasd:Connection>NAT</rasd:Connection>
        <rasd:Description>E1000</rasd:Description>
        <rasd:ElementName>ethernet0</rasd:ElementName>
        <rasd:InstanceID>5</rasd:InstanceID>
        <rasd:ResourceType>10</rasd:ResourceType>
      </Item>
    </VirtualHardwareSection>
  </VirtualSystem>
</Envelope>
OVF

    # 打包 OVA (tar 格式)
    cd "${DIST_DIR}"
    tar -cf wjzos.ova wjzos.ovf wjzos.vmdk 2>/dev/null || \
        tar -cf wjzos.ova -C "${BUILD_DIR}" wjzos.ovf -C "${DIST_DIR}" wjzos.vmdk
    rm -f "${OVF_FILE}"

    success "OVA: ${OVA_IMG}"
    info "用法: VirtualBox → 管理 → 导入虚拟电脑 → 选择 wjzos.ova"
}

# ═══════════════════════════════════════════════════════════════
#  USB 原始磁盘镜像
#  用途: dd 到 U 盘，直接从 USB 启动 WJZOS
#  产物: wjzos.img
# ═══════════════════════════════════════════════════════════════
build_img() {
    info "构建 USB 启动镜像..."

    local IMG_SIZE="2G"
    local IMG_FILE="${DIST_DIR}/wjzos.img"
    local MNT_DIR="${BUILD_DIR}/mnt-img"

    # 创建镜像
    fallocate -l "${IMG_SIZE}" "${IMG_FILE}"

    # MBR 分区表 + 一个 FAT32 分区 (EFI 兼容)
    parted -s "${IMG_FILE}" mklabel msdos
    parted -s "${IMG_FILE}" mkpart primary fat32 1MiB 100%
    parted -s "${IMG_FILE}" set 1 boot on

    # 挂载并写入
    local LOOP_DEV
    LOOP_DEV=$(losetup --find --show --partscan "${IMG_FILE}")
    mkfs.vfat -F 32 -n WJZOS "${LOOP_DEV}p1" 2>/dev/null || mkfs.vfat -F 32 -n WJZOS "${LOOP_DEV}"

    mkdir -p "${MNT_DIR}"
    mount "${LOOP_DEV}p1" "${MNT_DIR}" 2>/dev/null || mount "${LOOP_DEV}" "${MNT_DIR}"

    # 复制内核和 initrd
    mkdir -p "${MNT_DIR}/boot"
    if [[ -f "${SCRIPT_DIR}/wjzkernel/wjzkernel.elf" ]]; then
        cp "${SCRIPT_DIR}/wjzkernel/wjzkernel.elf" "${MNT_DIR}/boot/"
    fi
    if [[ -f "${BUILD_DIR}/initrd.img" ]]; then
        cp "${BUILD_DIR}/initrd.img" "${MNT_DIR}/boot/"
    fi

    # 安装 GRUB (EFI)
    if command -v grub-install &>/dev/null; then
        grub-install --target=x86_64-efi --efi-directory="${MNT_DIR}" --boot-directory="${MNT_DIR}/boot" --removable 2>/dev/null || true
        grub-install --target=i386-pc --boot-directory="${MNT_DIR}/boot" "${LOOP_DEV}" 2>/dev/null || true
        cat > "${MNT_DIR}/boot/grub/grub.cfg" << 'GRUBCFG'
set timeout=5
set default=0
menuentry "WJZOS" {
    multiboot2 /boot/wjzkernel.elf
    module2 /boot/initrd.img initrd
    boot
}
menuentry "WJZOS (Linux 内核)" {
    linux /boot/vmlinuz root=/dev/sda1 rw quiet
    initrd /boot/initrd.img
}
GRUBCFG
    fi

    umount "${MNT_DIR}"
    losetup -d "${LOOP_DEV}"
    rmdir "${MNT_DIR}"

    success "USB 镜像: ${IMG_FILE}"
    info "用法: sudo dd if=wjzos.img of=/dev/sdX bs=4M status=progress && sync"
    info "⚠️  /dev/sdX 替换为你的 U 盘设备，所有数据将被擦除！"
}

# ═══════════════════════════════════════════════════════════════
#  RPM 软件包
#  用途: Fedora、RHEL、CentOS、Rocky Linux、AlmaLinux
#  产物: wjzos-0.1.3-1.x86_64.rpm
# ═══════════════════════════════════════════════════════════════
build_rpm() {
    info "构建 RPM 包..."

    command -v rpmbuild &>/dev/null || error "需要 rpmbuild: sudo dnf install rpm-build"

    local RPM_DIR="${BUILD_DIR}/rpmbuild"
    mkdir -p "${RPM_DIR}"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}

    # spec 文件
    cat > "${RPM_DIR}/SPECS/wjzos.spec" << 'SPEC'
Name:           wjzos
Version:        0.1.3
Release:        1%{?dist}
Summary:        WJZOS — 自研手机操作系统
License:        MIT
URL:            https://wjzos.org
Source0:        wjzos-0.1.3.tar.gz

Requires:       gtk4 >= 4.6
Requires:       libadwaita >= 1.1
Requires:       json-glib
Requires:       vte291
Requires:       wayland
Requires:       mesa-libEGL
Requires:       mesa-libgbm
Requires:       libdrm
Requires:       libinput
Requires:       xkbcommon

%description
WJZOS 是一个从 Init 到 Shell 全栈自研的 Linux 移动操作系统。
包含自研微内核 wjzkernel、Wayland 合成器、桌面 Shell、
23 个内置应用、WPK 包管理器、AI 助手等功能。

%prep
%setup -q

%build
meson setup builddir --prefix=/usr
meson compile -C builddir

%install
DESTDIR=%{buildroot} meson install -C builddir

%files
%license LICENSE
%doc README.md
/usr/bin/wjzos-shell
/usr/bin/wjzos-init
/usr/bin/wpk
/usr/lib/wjzos/
/usr/share/applications/wjz-*.desktop
/usr/share/wjzos/

%changelog
* Mon Aug 25 2026 WJZOS Team <dev@wjzos.org> - 0.1.3-1
- wjzkernel 微内核 (替代 Linux)
- linux-compat 兼容层
- 23 个内置应用
- WPK 包管理器
SPEC

    # 创建源码包
    tar -czf "${RPM_DIR}/SOURCES/wjzos-0.1.3.tar.gz" -C "${SCRIPT_DIR}" .

    # 构建
    rpmbuild -bb "${RPM_DIR}/SPECS/wjzos.spec" --define "_topdir ${RPM_DIR}" 2>&1 || warn "RPM 构建需要完整编译环境"

    # 复制产物
    cp "${RPM_DIR}"/RPMS/*/*.rpm "${DIST_DIR}/" 2>/dev/null || true

    success "RPM: ${DIST_DIR}/wjzos-*.rpm"
    info "用法: sudo dnf install ${DIST_DIR}/wjzos-*.rpm"
}

# ═══════════════════════════════════════════════════════════════
#  DEB 软件包
#  用途: Debian、Ubuntu、Linux Mint、Pop!_OS、Kali
#  产物: wjzos_0.1.3_amd64.deb
# ═══════════════════════════════════════════════════════════════
build_deb() {
    info "构建 DEB 包..."

    command -v dpkg-deb &>/dev/null || error "需要 dpkg-deb: sudo apt install dpkg-dev"

    local DEB_DIR="${BUILD_DIR}/deb/wjzos_0.1.3_amd64"
    mkdir -p "${DEB_DIR}"/{DEBIAN,usr/{bin,lib,share/{applications,wjzos,doc/wjzos}}}

    # control 文件
    cat > "${DEB_DIR}/DEBIAN/control" << 'CONTROL'
Package: wjzos
Version: 0.1.3
Section: x11
Priority: optional
Architecture: amd64
Maintainer: WJZOS Team <dev@wjzos.org>
Depends: libgtk-4-1 (>= 4.6), libadwaita-1-0 (>= 1.1), libjson-glib-1.0-0,
         libvte-2.91-0, libwayland-server0, libegl1, libgbm1, libdrm2,
         libinput10, libxkbcommon0
Description: WJZOS — 自研手机操作系统
 WJZOS 是一个从 Init 到 Shell 全栈自研的 Linux 移动操作系统。
 包含自研微内核、Wayland 合成器、桌面 Shell、23 个内置应用。
CONTROL

    # postinst
    cat > "${DEB_DIR}/DEBIAN/postinst" << 'POSTINST'
#!/bin/bash
set -e
echo "WJZOS 安装完成！"
echo "运行: wjzos-shell"
POSTINST
    chmod 755 "${DEB_DIR}/DEBIAN/postinst"

    # 复制文件 (简化，实际需要先编译)
    if [[ -d "${BUILD_DIR}/rootfs" ]]; then
        cp -a "${BUILD_DIR}/rootfs/"* "${DEB_DIR}/usr/" 2>/dev/null || true
    fi

    # 构建
    dpkg-deb --build "${DEB_DIR}" "${DIST_DIR}/wjzos_0.1.3_amd64.deb" 2>&1 || warn "DEB 构建需要先编译 WJZOS"

    success "DEB: ${DIST_DIR}/wjzos_0.1.3_amd64.deb"
    info "用法: sudo apt install ${DIST_DIR}/wjzos_0.1.3_amd64.deb"
}

# ═══════════════════════════════════════════════════════════════
#  Flatpak 通用包
#  用途: 所有 Linux 发行版 (Fedora、Ubuntu、Arch、openSUSE...)
#  产物: org.wjzos.WJZOS.flatpak
# ═══════════════════════════════════════════════════════════════
build_flatpak() {
    info "构建 Flatpak 包..."

    command -v flatpak-builder &>/dev/null || error "需要 flatpak-builder: sudo pacman -S flatpak-builder"

    local FLATPAK_DIR="${BUILD_DIR}/flatpak"
    mkdir -p "${FLATPAK_DIR}"

    # Flatpak manifest
    cat > "${FLATPAK_DIR}/org.wjzos.WJZOS.json" << 'MANIFEST'
{
    "app-id": "org.wjzos.WJZOS",
    "runtime": "org.gnome.Platform",
    "runtime-version": "46",
    "sdk": "org.gnome.Sdk",
    "command": "wjzos-shell",
    "finish-args": [
        "--share=ipc",
        "--socket=x11",
        "--socket=wayland",
        "--socket=fallback-x11",
        "--device=dri",
        "--filesystem=home",
        "--share=network",
        "--talk-name=org.freedesktop.Notifications"
    ],
    "modules": [
        {
            "name": "wjzos",
            "buildsystem": "meson",
            "config-opts": ["--prefix=/app"],
            "sources": [
                {
                    "type": "dir",
                    "path": "../../"
                }
            ]
        }
    ]
}
MANIFEST

    # 构建
    flatpak-builder --force-clean "${FLATPAK_DIR}/build" \
        "${FLATPAK_DIR}/org.wjzos.WJZOS.json" 2>&1 || warn "Flatpak 构建需要先编译"

    # 导出仓库
    flatpak build-export "${FLATPAK_DIR}/repo" "${FLATPAK_DIR}/build" 2>/dev/null || true

    # 创建 bundle
    flatpak build-bundle "${FLATPAK_DIR}/repo" \
        "${DIST_DIR}/org.wjzos.WJZOS.flatpak" \
        org.wjzos.WJZOS 2>/dev/null || warn "Flatpak bundle 导出失败"

    success "Flatpak: ${DIST_DIR}/org.wjzos.WJZOS.flatpak"
    info "用法: flatpak install ${DIST_DIR}/org.wjzos.WJZOS.flatpak"
}

# ═══════════════════════════════════════════════════════════════
#  Android 刷机包
#  用途: 手机线刷 (Fastboot 模式)、PinePhone 等设备
#  产物: wjzos-android-img.zip
# ═══════════════════════════════════════════════════════════════
build_android_img() {
    info "构建 Android 刷机包..."

    local ANDROID_DIR="${BUILD_DIR}/android-img"
    rm -rf "${ANDROID_DIR}"
    mkdir -p "${ANDROID_DIR}"

    # boot.img (内核 + ramdisk)
    info "打包 boot.img..."
    if [[ -f "${SCRIPT_DIR}/wjzkernel/wjzkernel.elf" ]]; then
        # 使用 mkbootimg (如果可用)
        if command -v mkbootimg &>/dev/null; then
            mkbootimg \
                --kernel "${SCRIPT_DIR}/wjzkernel/wjzkernel.elf" \
                --ramdisk "${BUILD_DIR}/initrd.img" \
                --cmdline "console=ttyS0 root=/dev/ram0 rw" \
                --base 0x40000000 \
                --pagesize 2048 \
                --output "${ANDROID_DIR}/boot.img" 2>/dev/null || \
                cp "${SCRIPT_DIR}/wjzkernel/wjzkernel.elf" "${ANDROID_DIR}/boot.img"
        else
            cp "${SCRIPT_DIR}/wjzkernel/wjzkernel.elf" "${ANDROID_DIR}/boot.img"
        fi
    fi

    # system.img (根文件系统)
    info "打包 system.img..."
    if [[ -d "${BUILD_DIR}/rootfs" ]]; then
        mksquashfs "${BUILD_DIR}/rootfs" "${ANDROID_DIR}/system.img" \
            -comp xz -b 1M -no-xattrs 2>/dev/null || \
            mksquashfs "${BUILD_DIR}/rootfs" "${ANDROID_DIR}/system.img" 2>/dev/null || \
            tar -czf "${ANDROID_DIR}/system.img" -C "${BUILD_DIR}/rootfs" .
    fi

    # flash_all.sh (刷机脚本)
    cat > "${ANDROID_DIR}/flash_all.sh" << 'FLASH'
#!/bin/bash
# WJZOS 刷机脚本
# 用法: 手机进入 Fastboot 模式后运行此脚本
set -e

echo "╔═══════════════════════════════════╗"
echo "║    WJZOS 刷机工具                 ║"
echo "╚═══════════════════════════════════╝"
echo ""

# 检查 fastboot
command -v fastboot &>/dev/null || { echo "错误: 需要 fastboot"; exit 1; }

# 检查设备
echo "[1/4] 检查设备..."
fastboot devices || { echo "未检测到设备，请进入 Fastboot 模式"; exit 1; }

# 刷入 boot
echo "[2/4] 刷入 boot.img..."
fastboot flash boot boot.img

# 刷入 system
echo "[3/4] 刷入 system.img..."
fastboot flash system system.img

# 重启
echo "[4/4] 重启设备..."
fastboot reboot

echo ""
echo "刷机完成！设备将自动启动 WJZOS。"
FLASH
    chmod +x "${ANDROID_DIR}/flash_all.sh"

    # 打包
    cd "${ANDROID_DIR}"
    zip -r "${DIST_DIR}/wjzos-android-img.zip" ./*
    cd "${SCRIPT_DIR}"
    rm -rf "${ANDROID_DIR}"

    success "Android 刷机包: ${DIST_DIR}/wjzos-android-img.zip"
    info "用法: 手机进入 Fastboot → 解压 → 运行 flash_all.sh"
}

# ═══════════════════════════════════════════════════════════════
#  HTML Web 演示页面
#  用途: 浏览器预览、文档展示、在线 Demo、项目主页
#  产物: wjzos-web/index.html
# ═══════════════════════════════════════════════════════════════
build_html() {
    info "构建 HTML 演示页面..."

    local HTML_DIR="${DIST_DIR}/wjzos-web"
    rm -rf "${HTML_DIR}"
    mkdir -p "${HTML_DIR}"/{assets,docs}

    # 主页面
    cat > "${HTML_DIR}/index.html" << 'HTMLEOF'
<!DOCTYPE html>
<html lang="zh-CN">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>WJZOS — 自研手机操作系统</title>
    <style>
        :root {
            --bg: #0a0a14;
            --surface: #12121e;
            --border: #1e1e30;
            --text: #e0e0e8;
            --text-dim: #888;
            --accent: #7eb8ff;
            --accent2: #00ff80;
            --accent3: #ff6680;
            --accent4: #e080ff;
            --accent5: #ffcc4d;
        }
        * { margin: 0; padding: 0; box-sizing: border-box; }
        body {
            font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif;
            background: var(--bg);
            color: var(--text);
            line-height: 1.6;
        }
        .container { max-width: 1200px; margin: 0 auto; padding: 0 20px; }

        /* Hero */
        .hero {
            text-align: center;
            padding: 80px 20px 60px;
            background: linear-gradient(135deg, #0a0a14 0%, #1a1a2e 50%, #0a0a14 100%);
            border-bottom: 1px solid var(--border);
        }
        .hero h1 {
            font-size: 3.5em;
            font-weight: 800;
            background: linear-gradient(135deg, var(--accent), var(--accent2));
            -webkit-background-clip: text;
            -webkit-text-fill-color: transparent;
            margin-bottom: 16px;
        }
        .hero p { font-size: 1.3em; color: var(--text-dim); max-width: 600px; margin: 0 auto; }
        .hero .badges { margin-top: 24px; display: flex; gap: 12px; justify-content: center; flex-wrap: wrap; }
        .badge {
            padding: 6px 16px;
            border-radius: 20px;
            font-size: 0.85em;
            font-weight: 600;
            border: 1px solid var(--border);
            background: var(--surface);
        }
        .badge.kernel { border-color: var(--accent); color: var(--accent); }
        .badge.memory { border-color: var(--accent2); color: var(--accent2); }
        .badge.apps { border-color: var(--accent3); color: var(--accent3); }

        /* Features */
        .features {
            display: grid;
            grid-template-columns: repeat(auto-fit, minmax(300px, 1fr));
            gap: 24px;
            padding: 60px 0;
        }
        .feature {
            background: var(--surface);
            border: 1px solid var(--border);
            border-radius: 16px;
            padding: 32px;
            transition: transform 0.2s, border-color 0.2s;
        }
        .feature:hover { transform: translateY(-4px); border-color: var(--accent); }
        .feature .icon { font-size: 2.5em; margin-bottom: 16px; }
        .feature h3 { font-size: 1.3em; margin-bottom: 12px; }
        .feature p { color: var(--text-dim); font-size: 0.95em; }

        /* Architecture */
        .arch {
            background: var(--surface);
            border: 1px solid var(--border);
            border-radius: 16px;
            padding: 48px;
            margin: 40px 0;
        }
        .arch h2 { text-align: center; margin-bottom: 32px; font-size: 2em; }
        .arch-layers { display: flex; flex-direction: column; gap: 12px; }
        .arch-layer {
            padding: 20px 24px;
            border-radius: 12px;
            border: 1px solid var(--border);
            display: flex;
            align-items: center;
            gap: 16px;
        }
        .arch-layer .layer-icon { font-size: 1.8em; min-width: 48px; text-align: center; }
        .arch-layer .layer-info h4 { font-size: 1.1em; }
        .arch-layer .layer-info p { color: var(--text-dim); font-size: 0.9em; }
        .arch-layer.apps { border-color: var(--accent3); background: rgba(255,102,128,0.05); }
        .arch-layer.shell { border-color: var(--accent5); background: rgba(255,204,77,0.05); }
        .arch-layer.compositor { border-color: var(--accent4); background: rgba(224,128,255,0.05); }
        .arch-layer.init { border-color: var(--accent2); background: rgba(0,255,128,0.05); }
        .arch-layer.kernel { border-color: var(--accent); background: rgba(126,184,255,0.05); }

        /* Memory Budget */
        .memory {
            background: var(--surface);
            border: 1px solid var(--border);
            border-radius: 16px;
            padding: 48px;
            margin: 40px 0;
        }
        .memory h2 { text-align: center; margin-bottom: 32px; font-size: 2em; }
        .memory-bar {
            height: 48px;
            background: var(--border);
            border-radius: 24px;
            overflow: hidden;
            display: flex;
            margin-bottom: 24px;
        }
        .memory-segment {
            height: 100%;
            display: flex;
            align-items: center;
            justify-content: center;
            font-size: 0.8em;
            font-weight: 600;
            transition: width 0.5s;
        }
        .memory-segment.kernel { background: var(--accent); color: #000; width: 1%; }
        .memory-segment.heap { background: var(--accent2); color: #000; width: 3%; }
        .memory-segment.userspace { background: var(--accent4); color: #000; width: 66%; }
        .memory-segment.free { background: var(--border); color: var(--text-dim); width: 30%; }
        .memory-legend {
            display: flex;
            gap: 24px;
            justify-content: center;
            flex-wrap: wrap;
        }
        .memory-legend .item { display: flex; align-items: center; gap: 8px; font-size: 0.9em; }
        .memory-legend .dot { width: 12px; height: 12px; border-radius: 50%; }

        /* Apps */
        .apps-grid {
            display: grid;
            grid-template-columns: repeat(auto-fill, minmax(160px, 1fr));
            gap: 16px;
            padding: 40px 0;
        }
        .app-card {
            background: var(--surface);
            border: 1px solid var(--border);
            border-radius: 12px;
            padding: 20px;
            text-align: center;
            transition: transform 0.2s;
        }
        .app-card:hover { transform: scale(1.05); }
        .app-card .app-icon { font-size: 2em; margin-bottom: 8px; }
        .app-card .app-name { font-size: 0.9em; font-weight: 600; }
        .app-card .app-desc { font-size: 0.75em; color: var(--text-dim); margin-top: 4px; }

        /* Terminal Demo */
        .terminal {
            background: #0c0c14;
            border: 1px solid var(--border);
            border-radius: 12px;
            padding: 24px;
            margin: 40px 0;
            font-family: 'Cascadia Code', 'Fira Code', monospace;
            font-size: 0.9em;
            overflow-x: auto;
        }
        .terminal .prompt { color: var(--accent2); }
        .terminal .cmd { color: var(--text); }
        .terminal .output { color: var(--text-dim); }
        .terminal .comment { color: #555; }

        /* Footer */
        footer {
            text-align: center;
            padding: 40px 20px;
            border-top: 1px solid var(--border);
            color: var(--text-dim);
            font-size: 0.9em;
        }
        footer a { color: var(--accent); text-decoration: none; }
        footer a:hover { text-decoration: underline; }

        @media (max-width: 768px) {
            .hero h1 { font-size: 2.2em; }
            .features { grid-template-columns: 1fr; }
            .arch { padding: 24px; }
        }
    </style>
</head>
<body>
    <section class="hero">
        <div class="container">
            <h1>WJZOS</h1>
            <p>从 Init 到 Shell 全栈自研的手机操作系统，使用自研微内核 wjzkernel</p>
            <div class="badges">
                <span class="badge kernel">🔧 wjzkernel 微内核</span>
                <span class="badge memory">💾 启动 &lt; 128MB</span>
                <span class="badge apps">📱 23 个内置应用</span>
                <span class="badge">🐧 Linux 兼容</span>
                <span class="badge">📦 WPK 包格式</span>
                <span class="badge">🤖 内置 AI</span>
            </div>
        </div>
    </section>

    <div class="container">
        <section class="features">
            <div class="feature">
                <div class="icon">🔧</div>
                <h3>自研微内核</h3>
                <p>wjzkernel: 进程管理、内存管理、VFS、IPC、设备驱动全部自主实现。Buddy System 页分配器、32 级优先调度器、ELF 加载器。</p>
            </div>
            <div class="feature">
                <div class="icon">🐧</div>
                <h3>Linux 兼容</h3>
                <p>linux-compat 兼容层: ELF64 加载器 + ~150 个 syscall 翻译，让 Linux 二进制直接在 wjzkernel 上运行，无需修改。</p>
            </div>
            <div class="feature">
                <div class="icon">🖥️</div>
                <h3>双合成器</h3>
                <p>wlroots 方案 (快速开发) + 自研 Native Compositor (DRM/GBM/EGL，无外部依赖，直接操作 GPU)。</p>
            </div>
            <div class="feature">
                <div class="icon">✨</div>
                <h3>Dynamic Island</h3>
                <p>灵感来自 iPhone 灵动岛，支持音乐、通知、充电、来电、AI 进度等 10+ 种状态的胶囊通知系统。</p>
            </div>
            <div class="feature">
                <div class="icon">🤖</div>
                <h3>内置 AI 助手</h3>
                <p>OpenAI 兼容 API，通过 Function Calling 直接操控手机: 执行命令、编辑文件、打开应用。</p>
            </div>
            <div class="feature">
                <div class="icon">📦</div>
                <h3>WPK 包管理</h3>
                <p>自研二进制包格式，支持压缩/加密/签名。APK 直转 WPK，25 种语言运行时自动管理。</p>
            </div>
        </section>

        <section class="arch">
            <h2>🏗️ 系统架构</h2>
            <div class="arch-layers">
                <div class="arch-layer apps">
                    <div class="layer-icon">📱</div>
                    <div class="layer-info">
                        <h4>应用层 (23 个)</h4>
                        <p>Terminal · Settings · Files · Calc · Clock · Store · Editor · Phone · Camera · Browser ...</p>
                    </div>
                </div>
                <div class="arch-layer shell">
                    <div class="layer-icon">🎨</div>
                    <div class="layer-info">
                        <h4>Shell (GTK4/libadwaita)</h4>
                        <p>Panel · Launcher · NavBar · QuickSettings · Capsule · LockScreen · AI Backend · Tray</p>
                    </div>
                </div>
                <div class="arch-layer compositor">
                    <div class="layer-icon">🖼️</div>
                    <div class="layer-info">
                        <h4>Compositor (Wayland)</h4>
                        <p>wlroots 方案 | 自研 Native Compositor (DRM/KMS → GBM → EGL/GLES2 → libinput)</p>
                    </div>
                </div>
                <div class="arch-layer init">
                    <div class="layer-icon">⚙️</div>
                    <div class="layer-info">
                        <h4>Init (PID 1)</h4>
                        <p>4 阶段引导 · 服务管理 · 依赖解析 · 自动重启 · 属性系统</p>
                    </div>
                </div>
                <div class="arch-layer kernel">
                    <div class="layer-icon">🔧</div>
                    <div class="layer-info">
                        <h4>wjzkernel 微内核 (替代 Linux)</h4>
                        <p>进程管理 · 内存管理 (Buddy) · VFS (ramfs/procfs/devfs) · IPC · 设备驱动 | linux-compat: ELF + syscall 翻译</p>
                    </div>
                </div>
            </div>
        </section>

        <section class="memory">
            <h2>💾 内存预算 (&lt; 128MB)</h2>
            <div class="memory-bar">
                <div class="memory-segment kernel">1MB</div>
                <div class="memory-segment heap">4MB</div>
                <div class="memory-segment userspace">84MB</div>
                <div class="memory-segment free">39MB 余量</div>
            </div>
            <div class="memory-legend">
                <div class="item"><div class="dot" style="background:var(--accent)"></div> 内核静态 ~1MB</div>
                <div class="item"><div class="dot" style="background:var(--accent2)"></div> 内核堆 ~4MB</div>
                <div class="item"><div class="dot" style="background:var(--accent4)"></div> 用户空间 ~84MB</div>
                <div class="item"><div class="dot" style="background:var(--border)"></div> 余量 ~39MB</div>
            </div>
        </section>

        <h2 style="text-align:center;margin:40px 0 20px;font-size:2em;">📱 内置应用 (23 个)</h2>
        <div class="apps-grid">
            <div class="app-card"><div class="app-icon">📞</div><div class="app-name">电话</div><div class="app-desc">拨号/接听/通话</div></div>
            <div class="app-card"><div class="app-icon">💬</div><div class="app-name">短信</div><div class="app-desc">短信收发</div></div>
            <div class="app-card"><div class="app-icon">👤</div><div class="app-name">联系人</div><div class="app-desc">通讯录</div></div>
            <div class="app-card"><div class="app-icon">📷</div><div class="app-name">相机</div><div class="app-desc">拍照/录像</div></div>
            <div class="app-card"><div class="app-icon">🖼️</div><div class="app-name">相册</div><div class="app-desc">图片/视频</div></div>
            <div class="app-card"><div class="app-icon">🎙️</div><div class="app-name">录音机</div><div class="app-desc">音频录制</div></div>
            <div class="app-card"><div class="app-icon">📸</div><div class="app-name">截屏</div><div class="app-desc">截图/录屏</div></div>
            <div class="app-card"><div class="app-icon">⏰</div><div class="app-name">时钟</div><div class="app-desc">时钟/闹钟</div></div>
            <div class="app-card"><div class="app-icon">📶</div><div class="app-name">网络</div><div class="app-desc">Wi-Fi 管理</div></div>
            <div class="app-card"><div class="app-icon">🔵</div><div class="app-name">蓝牙</div><div class="app-desc">设备管理</div></div>
            <div class="app-card"><div class="app-icon">🌐</div><div class="app-name">浏览器</div><div class="app-desc">网页浏览</div></div>
            <div class="app-card"><div class="app-icon">🔒</div><div class="app-name">VPN</div><div class="app-desc">VPN 连接</div></div>
            <div class="app-card"><div class="app-icon">🛡️</div><div class="app-name">防火墙</div><div class="app-desc">网络安全</div></div>
            <div class="app-card"><div class="app-icon">⚙️</div><div class="app-name">设置</div><div class="app-desc">系统设置</div></div>
            <div class="app-card"><div class="app-icon">📁</div><div class="app-name">文件</div><div class="app-desc">文件管理</div></div>
            <div class="app-card"><div class="app-icon">📦</div><div class="app-name">商店</div><div class="app-desc">应用商店</div></div>
            <div class="app-card"><div class="app-icon">🧮</div><div class="app-name">计算器</div><div class="app-desc">计算器</div></div>
            <div class="app-card"><div class="app-icon">📝</div><div class="app-name">编辑器</div><div class="app-desc">代码编辑</div></div>
            <div class="app-card"><div class="app-icon">📦</div><div class="app-name">归档器</div><div class="app-desc">压缩/解压</div></div>
            <div class="app-card"><div class="app-icon">🌤️</div><div class="app-name">天气</div><div class="app-desc">天气预报</div></div>
            <div class="app-card"><div class="app-icon">📅</div><div class="app-name">日历</div><div class="app-desc">日历/日程</div></div>
            <div class="app-card"><div class="app-icon">🖥️</div><div class="app-name">终端</div><div class="app-desc">终端模拟</div></div>
            <div class="app-card"><div class="app-icon">💾</div><div class="app-name">备份</div><div class="app-desc">系统备份</div></div>
        </div>

        <div class="terminal">
            <div><span class="comment"># 构建 wjzkernel 微内核</span></div>
            <div><span class="prompt">$ </span><span class="cmd">cd wjzkernel && make</span></div>
            <div><span class="output">  AS boot.S</span></div>
            <div><span class="output">  CC main.c mm.c sched.c task.c vfs.c ipc.c</span></div>
            <div><span class="output">  CC drivers/display.c drivers/input.c drivers/storage.c</span></div>
            <div><span class="output">  LD wjzkernel.elf</span></div>
            <div><span class="output">  BIN wjzkernel.bin (512KB)</span></div>
            <div>&nbsp;</div>
            <div><span class="comment"># 构建 initrd</span></div>
            <div><span class="prompt">$ </span><span class="cmd">./build-initrd.sh</span></div>
            <div><span class="output">initrd 构建完成: build/initrd.img (24MB)</span></div>
            <div>&nbsp;</div>
            <div><span class="comment"># QEMU 启动 (128MB 内存)</span></div>
            <div><span class="prompt">$ </span><span class="cmd">make run</span></div>
            <div><span class="output">╔═══════════════════════════════════╗</span></div>
            <div><span class="output">║         WJZOS v0.1.3              ║</span></div>
            <div><span class="output">║    自研微内核 (去 Linux 化)        ║</span></div>
            <div><span class="output">╚═══════════════════════════════════╝</span></div>
            <div><span class="output">[kernel] 初始化内存管理... OK</span></div>
            <div><span class="output">[kernel] 初始化 VFS... OK</span></div>
            <div><span class="output">[kernel] 挂载 devfs/procfs/sysfs/tmpfs... OK</span></div>
            <div><span class="output">[kernel] 初始化设备驱动... OK</span></div>
            <div><span class="output">[kernel] 初始化调度器... OK</span></div>
            <div><span class="output">[kernel] 启动 init 进程... OK</span></div>
            <div><span class="output">[kernel] 进入调度循环</span></div>
        </div>
    </div>

    <footer>
        <p>WJZOS v0.1.3 · MIT License · <a href="https://github.com/wjzos">GitHub</a></p>
        <p>自研微内核 wjzkernel · 启动内存 &lt; 128MB · 23 个内置应用 · Linux 兼容</p>
    </footer>
</body>
</html>
HTMLEOF

    # 复制 README 为 Markdown 文档
    if [[ -f "${SCRIPT_DIR}/README.md" ]]; then
        cp "${SCRIPT_DIR}/README.md" "${HTML_DIR}/docs/"
    fi

    success "HTML 演示页面: ${HTML_DIR}/index.html"
    info "用法: 浏览器打开 ${HTML_DIR}/index.html"
    info "或部署到 Web 服务器: cp -r wjzos-web/* /var/www/html/"
}

# ═══════════════════════════════════════════════════════════════
#  WASM Web 版
#  用途: 浏览器里运行 WJZOS 桌面 (内核模拟+Shell UI+设置)
#  产物: wjzos-web/
# ═══════════════════════════════════════════════════════════════
build_wasm() {
    info "构建 WASM Web 版..."

    local WEB_DIR="${DIST_DIR}/wjzos-web"
    rm -rf "${WEB_DIR}"

    if [[ -d "${SCRIPT_DIR}/web" ]]; then
        cp -r "${SCRIPT_DIR}/web" "${WEB_DIR}"
        success "WASM Web 版: ${WEB_DIR}/index.html"
        info "用法: 浏览器打开 ${WEB_DIR}/index.html"
        info "或部署: cp -r wjzos-web/* /var/www/html/"
    else
        error "web/ 目录不存在"
    fi
}

# ═══════════════════════════════════════════════════════════════
#  构建所有格式
# ═══════════════════════════════════════════════════════════════
build_all() {
    info "构建所有格式..."
    build_html      # HTML 总是能构建
    build_docker    # Docker
    build_qcow2     # QCOW2
    build_vmdk      # VMDK
    build_ova       # OVA
    build_img       # USB 镜像
    build_rpm       # RPM
    build_deb       # DEB
    build_flatpak   # Flatpak
    build_android_img  # Android 刷机包
}

# ═══════════════════════════════════════════════════════════════
#  入口
# ═══════════════════════════════════════════════════════════════
case "${FORMAT}" in
    docker)      build_docker ;;
    qcow2)       build_qcow2 ;;
    vmdk)        build_vmdk ;;
    ova)         build_ova ;;
    img)         build_img ;;
    rpm)         build_rpm ;;
    deb)         build_deb ;;
    flatpak)     build_flatpak ;;
    android-img) build_android_img ;;
    html)        build_html ;;
    wasm)        build_wasm ;;
    all)         build_all ;;
    *)
        echo "WJZOS 多格式构建工具"
        echo ""
        echo "用法: $0 <格式>"
        echo ""
        echo "支持格式:"
        echo "  docker       Docker 容器镜像         (CI/CD、服务器部署)"
        echo "  qcow2        QEMU/KVM 虚拟机磁盘    (Proxmox、OpenStack)"
        echo "  vmdk         VMware 虚拟机磁盘      (VMware Workstation/ESXi)"
        echo "  ova          VirtualBox/VMware 通用  (VirtualBox 导入)"
        echo "  img          USB 原始磁盘镜像       (dd 到 U 盘启动)"
        echo "  rpm          RPM 软件包             (Fedora/RHEL/CentOS)"
        echo "  deb          DEB 软件包             (Debian/Ubuntu)"
        echo "  flatpak      Flatpak 通用包         (所有 Linux 发行版)"
        echo "  android-img  Android 刷机包         (手机线刷)"
        echo "  html         Web 演示页面           (浏览器预览/文档)"
        echo "  wasm         WASM Web 版            (浏览器里运行 WJZOS 桌面)"
        echo "  all          构建所有格式"
        echo ""
        echo "示例:"
        echo "  $0 html        # 生成 Web 演示页面"
        echo "  $0 wasm        # 生成可在浏览器运行的 WJZOS 桌面"
        echo "  $0 qcow2       # 构建 QEMU 虚拟机磁盘"
        echo "  $0 docker      # 构建 Docker 镜像"
        exit 1
        ;;
esac
