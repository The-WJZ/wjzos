# WJZOS Windows 构建指南

在 Windows 上将 WJZOS 编译成可启动的 ISO 镜像。

---

## 快速开始

### 方法一：双击运行
双击 `iso/build-iso-windows.bat`，选择构建模式即可。

### 方法二：PowerShell 命令
```powershell
# WSL 模式 (推荐)
.\iso\build-iso-windows.ps1 -Mode WSL

# Docker 模式
.\iso\build-iso-windows.ps1 -Mode Docker

# 原生模式
.\iso\build-iso-windows.ps1 -Mode Native
```

---

## 三种构建模式对比

| 特性 | WSL | Docker | Native |
|------|-----|--------|--------|
| 难度 | ★☆☆ | ★★☆ | ★★★ |
| 速度 | 快 | 中 | 快 |
| 完整编译 | ✅ | ✅ | ❌ (需预编译) |
| 推荐度 | ⭐⭐⭐ | ⭐⭐ | ⭐ |

---

## 模式 1: WSL 构建 [推荐]

最简单的方式，通过 Windows Subsystem for Linux 调用完整的 Linux 工具链。

### 前置准备

1. **安装 WSL**（管理员 PowerShell）：
```powershell
wsl --install
```

2. **安装 Arch Linux**（推荐）：
```powershell
wsl --install -d ArchLinux
```

3. **在 WSL 中安装构建工具**：
```bash
# 进入 WSL
wsl

# 如果是 Arch Linux
sudo pacman -Syu
sudo pacman -S archiso squashfs-tools cdrtools meson gcc pkg-config \
    gtk4 libadwaita json-glib vte3 wayland wayland-protocols \
    libdrm mesa gbm egl fontconfig freetype2 libpng cairo zstd

# 如果是 Ubuntu/Debian
sudo apt update
sudo apt install build-essential meson squashfs-tools genisoimage \
    libgtk-4-dev libadwaita-1-dev libjson-glib-dev libvte-2.91-dev \
    libwayland-dev libdrm-dev libegl-dev libgles-dev libgbm-dev \
    libcairo2-dev libfontconfig-dev libfreetype-dev libpng-dev libzstd-dev
```

4. **编译 C 组件**（可选，获得完整功能）：
```bash
cd /mnt/c/路径/到/wjzos项目
meson setup builddir --prefix=/usr
meson compile -C builddir
```

### 运行构建
```powershell
.\iso\build-iso-windows.ps1 -Mode WSL
```

### 输出
```
build/wjzos-20260607.iso
```

---

## 模式 2: Docker 构建

使用 Docker 容器自动完成所有步骤，无需手动配置 Linux 环境。

### 前置准备

1. **安装 Docker Desktop**：
   下载：https://docker.com/products/docker-desktop

2. 确保 Docker Desktop 正在运行（系统托盘有 Docker 图标）

### 运行构建
```powershell
.\iso\build-iso-windows.ps1 -Mode Docker
```

### 工作原理
- 自动创建包含 Arch Linux 和所有构建依赖的 Docker 镜像
- 在容器内编译 C 组件
- 在容器内生成 ISO
- 将结果从容器中提取到 Windows 文件系统

### 输出
```
build/wjzos-20260607.iso
```

---

## 模式 3: 纯 Windows 原生构建

不依赖 WSL 或 Docker，但功能有限（无法编译 C 组件）。

### 前置准备

1. **安装 ISO 生成工具**（任选其一）：

   **选项 A: oscdimg (Windows ADK)**
   ```
   下载 Windows ADK: https://learn.microsoft.com/windows-hardware/get-started/adk-install
   安装时勾选 "部署工具"
   ```

   **选项 B: mkisofs (Chocolatey)**
   ```powershell
   # 安装 Chocolatey (如果没有)
   Set-ExecutionPolicy Bypass -Scope Process -Force
   [System.Net.ServicePointManager]::SecurityProtocol = [System.Net.ServicePointManager]::SecurityProtocol -bor 3072
   iex ((New-Object System.Net.WebClient).DownloadString('https://community.chocolatey.org/install.ps1'))

   # 安装 mkisofs
   choco install cdrtools
   ```

   **选项 C: xorriso (Chocolatey)**
   ```powershell
   choco install xorriso
   ```

2. **编译 C 组件**（如需完整功能）：
   在 WSL 中执行：
   ```bash
   cd /mnt/c/路径/到/wjzos项目
   meson setup builddir --prefix=/usr
   meson compile -C builddir
   ```
   编译完成后回到 Windows 继续。

### 运行构建
```powershell
.\iso\build-iso-windows.ps1 -Mode Native
```

### 输出
- 如果有 ISO 工具：`build/wjzos-20260607.iso`
- 如果没有 ISO 工具：`build/wjzos-20260607.sfs`（SquashFS 文件）

---

## 烧录 ISO 到 U 盘

### 方法 1: Rufus (推荐)
1. 下载 Rufus: https://rufus.ie
2. 选择 U 盘
3. 选择 WJZOS ISO
4. 分区类型选 GPT
5. 点击 "开始"

### 方法 2: dd (WSL)
```bash
# 查找 U 盘设备
lsblk

# 烧录 (替换 sdX 为你的 U 盘)
sudo dd if=/mnt/c/路径/到/wjzos.iso of=/dev/sdX bs=4M status=progress
sync
```

### 方法 3: Etcher
1. 下载 Etcher: https://balena.io/etcher
2. 选择 ISO 文件
3. 选择 U 盘
4. 点击 Flash

---

## 常见问题

### Q: WSL 模式报错 "没有安装发行版"
```powershell
wsl --install -d ArchLinux
# 或
wsl --install -d Ubuntu
```

### Q: Docker 模式报错 "Cannot connect to the Docker daemon"
确保 Docker Desktop 正在运行。检查系统托盘是否有 Docker 鲸鱼图标。

### Q: 原生模式没有 ISO 工具
安装 Chocolatey 后运行：
```powershell
choco install cdrtools
```

### Q: 想编译 C 组件但不想装 WSL
使用 Docker 模式——它会在容器内自动编译所有 C 组件。

### Q: ISO 太大怎么办？
SquashFS 使用 xz 压缩，通常会比根文件系统小很多。如果仍然太大，可以在 `build-iso-windows.ps1` 中调整压缩参数。

---

## 架构说明

```
WJZOS ISO 结构:
├── boot/          # 引导文件
├── etc/           # 系统配置
│   ├── os-release
│   └── skel/      # 用户默认配置
├── opt/
│   ├── wjzos/     # WJZOS 核心
│   │   ├── config/    # 配置文件
│   │   ├── shell/     # Shell 组件
│   │   └── *.sh       # 安装脚本
│   └── wpk/       # 包管理器数据
├── usr/
│   ├── bin/       # 可执行文件
│   ├── lib/       # 库文件
│   └── share/     # 共享数据
└── ...            # 标准 Linux 目录结构
```

---

## 相关文件

- `iso/build-iso.sh` — Linux 原版构建脚本
- `iso/build-iso-windows.ps1` — Windows PowerShell 构建脚本
- `iso/build-iso-windows.bat` — Windows 批处理启动器
- `build-phone.sh` — PinePhone 镜像构建
- `mkwpk.py` — WPK 包打包工具
