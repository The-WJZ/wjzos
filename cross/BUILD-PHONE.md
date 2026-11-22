# WJZOS 构建指南

支持多种设备的交叉编译和镜像构建。

## 支持的设备

| 设备 | 架构 | 状态 |
|------|------|------|
| 通用 x86_64 | x86_64 | ✅ 主要支持 |
| 通用 ARM64 | aarch64 | ✅ 支持 |
| PinePhone | aarch64 | ✅ 支持 |
| PinePhone Pro | aarch64 | ⚠️ 需适配内核 |

## 本地编译 (x86_64)

```bash
# 安装依赖
sudo apt install meson ninja-build gcc pkg-config \
    libgtk-4-dev libadwaita-1-dev libjson-glib-dev libvte-2.91-dev \
    libwayland-dev libdrm-dev libegl-dev libgles-dev libgbm-dev \
    libinput-dev libxkbcommon-dev libfontconfig-dev libfreetype-dev \
    libpng-dev libcairo2-dev libzstd-dev liblzma-dev

# 编译
meson setup build --prefix=/usr
meson compile -C build

# 安装
sudo meson install -C build
```

## 交叉编译 (aarch64)

```bash
# 安装交叉编译工具链
sudo apt install gcc-aarch64-linux-gnu g++-aarch64-linux-gnu

# 如果有 aarch64 sysroot (包含 GTK4 等库的 aarch64 版本):
./cross/build-aarch64.sh /path/to/aarch64-sysroot

# 产物: destdir-aarch64/usr/bin/wjzos-shell 等
```

## ISO 构建

```bash
# Linux
sudo ./iso/build-iso.sh

# Windows (WSL/Docker)
.\iso\build-iso-windows.ps1 -Mode WSL
```

## 手机镜像构建

```bash
# 通用 ARM64 设备
./build-phone.sh local --device generic-arm64

# PinePhone
./build-phone.sh local --device pinephone

# 使用 pmbootstrap
./build-phone.sh pmbootstrap --device pinephone
```

## 文件说明

```
cross/
├── aarch64.ini           # aarch64 交叉编译配置
├── x86_64.ini            # x86_64 交叉编译配置
├── build-aarch64.sh      # aarch64 交叉编译脚本
└── BUILD-PHONE.md        # 本文档
```
