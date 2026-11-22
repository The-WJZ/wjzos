# WJZOS 模块化重构方案

> 状态：**待确认** — 确认后再动代码
> 日期：2026-09-25

---

## 1. 决策记录

| # | 议题 | 决定 |
|---|------|------|
| D1 | 内核改名 | `WJZKernel` → **`WJZKernel`**，仅改名，实现不动 |
| D2 | linux-compat | 它只是**一个模块**，其他模块不依赖它 |
| D3 | 模块化目标 | **少了任一模块系统仍能运行**，方便开发 |
| D4 | 系统定位 | **以电脑为中心，适配手机屏幕**（非手机系统） |
| D5 | 桌面 GUI | **Iced** |
| D6 | 合成器 | **纯 Rust 自研**（DRM/Wayland 协议栈从头写） |
| D7 | 设置 | **Rust**（原 C# 取消），UI 仿 ClassIsland 风格，代码自写（**MIT**，不复制其 GPL 代码） |
| D8 | 应用 | **不重写**，`apps/` 留原地继续以 GTK4 构建 |
| D9 | 旧 C 代码 | `shell/` + `compositor/` + `compositor-native/` → `legacy/`，保留不删 |
| D10 | 开发环境 | **Windows 写码 + WSL 编译** |
| D11 | 运行目标 | 新 Rust 桌面 **只跑 WJZKernel** |

---

## 2. 新定位与目标形态

```
┌──────────────────────────────────────────────────────────┐
│  应用层    apps/ (GTK4, C) — 不重写，23 个应用           │
├──────────────────────────────────────────────────────────┤
│  设置      wjz-settings (Rust + Iced，仿 ClassIsland UI)  │
├──────────────────────────────────────────────────────────┤
│  桌面壳    wjz-shell (Rust + Iced)                        │
│            panel · launcher · capsule · notification ·    │
│            quick-settings · lock-screen · search · AI     │
├──────────────────────────────────────────────────────────┤
│  合成器    wjz-compositor (纯 Rust 自研)                  │
│            DRM/KMS → GBM → EGL/GLES2 · Wayland 协议      │
├──────────────────────────────────────────────────────────┤
│  系统服务  modules/ (C)                                   │
│            sys-services · hal · ipc · libwjz · wpk        │
├──────────────────────────────────────────────────────────┤
│  初始化    init/ (PID 1)                                  │
├──────────────────────────────────────────────────────────┤
│  WJZKernel 微内核  ┌ linux-compat (可选模块) ┐                │
│                │ 进程 内存 VFS IPC 驱动  │                │
└──────────────────────────────────────────────────────────┘
```

**WJZKernel = 纯命令行系统**（无图形界面，类似 Linux），通过 shell 执行命令。
**桌面 = 独立的 Rust 用户态**，是 WJZKernel 上的一个"发行版层"，可整体装配或整体卸下。

**设计取向（以电脑为中心）**：鼠标键盘为第一输入，触屏为辅；单窗口 → 多窗口 → 多显示器；
响应式断点覆盖 4K 桌面 / 笔记本 / 平板 / 手机屏（不是为手机设计再放大）。

---

## 3. 模块化规范

### 3.1 三条硬规则

**R1 — 编译隔离**
模块只能 include 其他模块的**公开头文件**，路径统一为 `include/<模块名>/*.h`。
禁止 include 其他模块目录内部的头。

```c
#include "wjzhal.h"        /* ❌ 现状：靠 include_directories 指进去 */
#include <hal/wjzhal.h>    /* ✅ 目标：只经公开头 */
```

**R2 — 开关隔离**
每个模块一个构建开关（meson option / cargo feature）。
关掉模块 M 后，依赖 M 的模块必须**仍能编译**，通过能力探测走降级路径。

```
meson setup build -Dmodule_bluetooth=false -Dmodule_camera=false
cargo build --no-default-features --features "-settings,-ai"
```

**R3 — 运行期降级**
模块缺失时返回 `-ENOSYS` / 查询接口返回 `false`，**主流程不崩**。
UI 层表现为"该功能不可用"，而非崩溃或空白。

### 3.2 依赖方向（单向 DAG，禁止环）

```
L0  WJZKernel (内核)
L1  linux-compat        ← 内核域内，可整块关闭
L2  init
L3  hal · ipc · libwjz  ← 互不依赖
L4  sys-services        ← 依赖 L3，不依赖任何 GUI
    wpk (CLI)           ← 依赖 L3
L5  apps (GTK4)         ← 依赖 L4
    desktop/* (Rust)     ← 依赖 L4 (FFI) + L3 (IPC)
L6  shell / settings (Rust GUI) ← 依赖 L5 之下的服务，不依赖 L5
```

**关键点**：`sys-services` 必须位于**任何 GUI 之下**（现状它躺在 `shell/` 里，见 §9）。

### 3.3 "少了哪个都能跑"的准确含义

| 场景 | 行为 |
|------|------|
| 关掉 `modules/hal` | 内核 + init + 命令行照常；桌面启动，电池/亮度/蓝牙等卡片显示"不可用" |
| 关掉 `linux-compat` | WJZKernel 原生二进制照常；GTK4 应用与 Rust 桌面（若为 Linux ELF）无法启动 |
| 关掉 `desktop/` | 纯命令行系统，`WJZKernel` 正常工作 |
| 关掉 `apps/` | 桌面照常，启动器无第三方应用条目 |
| 关掉 `desktop/crates/wjz-settings` | 桌面照常，设置入口隐藏 |
| 关掉 `modules/ipc` | 跨进程服务失效，各模块本地降级 |

---

## 4. 模块清单

### 4.1 C 模块（meson）

| 模块 | 现位置 | 新位置 | 行数 | 开关 |
|------|--------|--------|------|------|
| `WJZKernel` 内核 | `WJZKernel/` | `WJZKernel/` | 2,727 | 必选 |
| `linux-compat` | `linux-compat/` | `linux-compat/` | 1,396 | `-Dlinux_compat=` |
| `init` | `init/` | `init/` | 632 | 必选 |
| `hal` | `wjzhal/` | `modules/hal/` | 959 | `-Dmodule_hal=` |
| `ipc` | `wjzipc/` | `modules/ipc/` | 656 | `-Dmodule_ipc=` |
| `sys-services` | `shell/system-services.{c,h}` | `modules/sys-services/` | 630+ | `-Dmodule_sys_services=` |
| `libwjz` | `libwjz/` | `modules/libwjz/` | 2,610 | `-Dmodule_wpk=` |
| `wpk` | `wpk/` | `modules/wpk/` | 354 | 同上 |
| `libwjzposix` | `libwjzposix/` | `modules/libwjzposix/` | 454 | 可选 |
| `apps` | `apps/` | `apps/`（不动） | 5,645 | `-Dmodule_apps=` |

### 4.2 Rust workspace

| crate | 职责 | 对应旧代码 |
|-------|------|-----------|
| `wjz-protocols` | Wayland 协议对象（surface/xdg-shell/seat/shm/layer-shell/dmabuf） | `compositor-native/protocols/` |
| `wjz-drm` | DRM/KMS：resources、connector、CRTC、plane、atomic commit、page flip | `compositor-native/drm.c` |
| `wjz-gbm` | GBM device / buffer object / FB | `compositor-native/gbm.c` |
| `wjz-gl` | EGL context + GLES2 合成渲染器 | `compositor-native/renderer.c` |
| `wjz-input` | libinput/evdev → 协议事件，**手势状态机** | `compositor-native/input.c` |
| `wjz-wm` | 窗口管理：命中测试、焦点、堆叠、移动/缩放/最大化 | `compositor-native/wm.c` |
| `wjz-anim` | 窗口动画与缓动函数 | `compositor-native/animation.c` |
| `wjz-compositor` | 主程序，组装上述 crate | `compositor-native/main.c` |
| `wjz-ipc` | `wjzipc` 的 Rust FFI 绑定 | — |
| `wjz-hal` | `wjzhal` 的 Rust FFI 绑定 | — |
| `wjz-services` | 147 个 `svc_*` 的 Rust 封装（高层 API） | `shell/system-services.h` |
| `wjz-shell` | 桌面壳（Iced） | `shell/` |
| `wjz-settings` | 设置应用（Iced，仿 ClassIsland 视觉） | `apps/settings/` + `apps_ui/settings.c` |
| `wjz-common` | 共享类型、主题、响应式断点、错误处理 | — |

### 4.3 不参与构建（保留作参照）

- `legacy/shell/`、`legacy/compositor/`、`legacy/compositor-native/`
- `apps_ui/` — 29 个 UI 源文件，**当前就没被 meson 引用**，是备用 UI 稿件

---

## 5. 目标目录结构

```
wjzos/
├── WJZKernel/                        # ★ 微内核（原 WJZKernel）
│   ├── boot.S  main.c  mm.c  sched.c  task.c  vfs.c  ipc.c
│   ├── drivers/{display,input,storage}.c
│   ├── include/WJZKernel/WJZKernel.h     # ★ 公开头（R1 规则）
│   ├── linker.ld  Makefile  build-initrd.sh
│   └── meson.build
│
├── linux-compat/                 # Linux ABI（内核域内可选模块）
│   ├── elf_loader.c  syscall_table.c  virtfs.c
│   └── include/linux-compat/linux_compat.h
│
├── init/                         # PID 1
│
├── modules/                      # ★ C 系统模块（各自可开关）
│   ├── hal/                      #   原 wjzhal —  硬件抽象
│   │   ├── include/hal/wjzhal.h
│   │   └── wjzhal_linux.c
│   ├── ipc/                      #   原 wjzipc —  自研 IPC（替代 D-Bus）
│   │   ├── include/ipc/wjzipc.h
│   │   └── wjzipc.c
│   ├── sys-services/             # ★ 从 shell/ 抽出，GTK-free
│   │   ├── include/sys-services/system-services.h
│   │   └── system-services.c
│   ├── libwjz/                   #   WPK 核心库
│   ├── wpk/                      #   包管理 CLI
│   └── libwjzposix/
│
├── apps/                         # GTK4 应用（不动，23 个）
│
├── desktop/                      # ★ Rust workspace
│   ├── Cargo.toml
│   ├── crates/
│   │   ├── wjz-common/
│   │   ├── wjz-protocols/        # ┐
│   │   ├── wjz-drm/              # │
│   │   ├── wjz-gbm/              # │ 合成器
│   │   ├── wjz-gl/               # │
│   │   ├── wjz-input/            # │
│   │   ├── wjz-wm/               # │
│   │   ├── wjz-anim/             # │
│   │   ├── wjz-compositor/       # ┘
│   │   ├── wjz-ipc/              # FFI
│   │   ├── wjz-hal/              # FFI
│   │   ├── wjz-services/         # svc_* 高层封装
│   │   ├── wjz-shell/            # 桌面壳
│   │   └── wjz-settings/         # 设置
│   └── assets/                   # 图标、字体、主题
│
├── legacy/                       # ★ 旧 C 桌面，保留不删
│   ├── shell/                    #   原 shell/
│   ├── compositor/               #   原 compositor/（wlroots 方案）
│   ├── compositor-native/        #   原 compositor-native/
│   └── apps_ui/                  #   原 apps_ui/（未参与构建的 UI 稿）
│
├── config/  cross/  iso/  vm/  base/  font/  icos/  web/
├── docs/                          #   本文件
├── examples/  tools/
│
├── meson.build                    # C 侧总构建
├── meson_options.txt              # ★ 每模块一个 option
├── Cargo.toml                     # ★ Rust workspace 总入口
├── build.sh  build.bat  build-phone.sh
└── apk2wpk.py  mkwpk.py  grammar.md  README.md
```

---

## 6. WJZKernel 改名方案

### 6.1 范围

| 项目 | 现名 | 新名 |
|------|------|------|
| 目录 | `WJZKernel/` | `WJZKernel/` |
| 内核 ELF | `WJZKernel.elf` | `WJZKernel.elf` |
| 内核 BIN | `WJZKernel.bin` | `WJZKernel.bin` |
| ISO | `WJZKernel.iso` | `WJZKernel.iso` |
| 头文件 | `WJZKernel.h` | `include/WJZKernel/WJZKernel.h` |
| 符号前缀 | `wjz_` | **`WJZKernel_`**（见 6.2） |
| 错误码 | `WJZ_*` | `WJZKERNEL_*` |

### 6.2 为什么要连符号前缀一起改

当前三套 C 模块共用 `wjz_` 前缀，已造成命名空间混用：

| 模块 | 前缀 | 例 |
|------|------|-----|
| 内核 | `wjz_` | `wjz_ipc_send` `wjz_mm_init` `wjz_vfs_open` |
| `wjzipc` | `wjz_` | `wjz_ipc_call` `wjz_ipc_msg_new` |
| `wjzhal` | `wjz_` | `wjz_hal_battery_pct` `wjz_hal_exec` |

内核的 `wjz_ipc_send/recv` 与 `wjzipc` 的 `wjz_ipc_*` 已在同一命名空间。
改内核前缀为 `WJZKernel_` 可一次性切开：**内核域 = `WJZKernel_`，用户态域 = `wjz_`**。

### 6.3 改名影响面

- `WJZKernel/` 内全部源文件
- `linux-compat/`（`#include "WJZKernel.h"`、`-I WJZKernel`）
- `WJZKernel/Makefile`、`WJZKernel/meson.build`、`WJZKernel/build-initrd.sh`
- 顶层 `meson.build` 的 `subdir('WJZKernel')`
- `README.md`、`WJZKernel/MEMORY_BUDGET.md`、`cross/`、`iso/` 中的引用

**不改**：`wjz_hal_*`、`wjz_ipc_*`（用户态）、`libwjz` 的符号。

**方式**：脚本批量替换 + 编译验证，属低风险机械改动。

---

## 7. Rust Workspace 设计

```toml
# Cargo.toml (workspace root)
[workspace]
resolver = "2"
members = [
    "desktop/crates/wjz-common",
    "desktop/crates/wjz-protocols",
    "desktop/crates/wjz-drm",
    "desktop/crates/wjz-gbm",
    "desktop/crates/wjz-gl",
    "desktop/crates/wjz-input",
    "desktop/crates/wjz-wm",
    "desktop/crates/wjz-anim",
    "desktop/crates/wjz-compositor",
    "desktop/crates/wjz-ipc",
    "desktop/crates/wjz-hal",
    "desktop/crates/wjz-services",
    "desktop/crates/wjz-shell",
    "desktop/crates/wjz-settings",
]

[workspace.package]
edition = "2021"
license = "MIT"
```

**Feature 开关**（对应 R2）：

```toml
# wjz-shell/Cargo.toml
[features]
default = ["settings", "ai", "notifications", "lock-screen"]
settings  = []
ai        = []
bluetooth = []
camera    = []
```

**目标三元组**：`x86_64-unknown-linux-gnu`（WSL 内原生产出 Linux ELF，
经 `linux-compat` 在 WJZKernel 上运行）。

---

## 8. 合成器（纯 Rust 自研）

### 8.1 分层

```
┌─────────────────────────────────────────────┐
│ wjz-compositor  主进程 · 事件循环 · 组装      │
├──────────────┬──────────────┬───────────────┤
│ wjz-wm       │ wjz-input    │ wjz-anim      │
│ 焦点/堆叠/    │ libinput →   │ 打开/关闭/     │
│ 移动缩放      │ 手势状态机    │ 焦点切换动画    │
├──────────────┴──────────────┴───────────────┤
│ wjz-protocols   Wayland 协议对象             │
├─────────────────────────────────────────────┤
│ wjz-gl   EGL context · GLES2 着色器 · 纹理   │
├─────────────────────────────────────────────┤
│ wjz-gbm  GBM device · buffer object · FB    │
├─────────────────────────────────────────────┤
│ wjz-drm   DRM/KMS · atomic · page flip      │
└─────────────────────────────────────────────┘
```

### 8.2 必须支持的协议（apps 是 GTK4 客户端）

GTK4 要跑起来，协议集合不小：

| 协议 | 用途 | 必需 |
|------|------|------|
| `wl_compositor` / `wl_surface` / `wl_region` | 基础 surface | ✅ |
| `wl_shm` / `wl_shm_pool` / `wl_buffer` | 软件渲染缓冲 | ✅ |
| `wl_seat` / `wl_keyboard` / `wl_pointer` / `wl_touch` | 输入 | ✅ |
| `xdg_wm_base` / `xdg_surface` / `xdg_toplevel` | 窗口 | ✅ |
| `xdg_popup` | 菜单/下拉 | ✅ |
| `wl_subcompositor` | 子 surface | ✅ |
| `wl_output` | 输出/缩放 | ✅ |
| `zwp_linux_dmabuf_v1` | 零拷贝（GTK4 默认路径） | ⚠️ 强烈建议 |
| `wp_viewporter` | 缩放 | ⚠️ 建议 |
| `zwp_relative_pointer` / `zwp_pointer_constraints` | 指针锁定 | 可选 |
| `wp_presentation_time` | 帧时序 | 可选 |
| `zwlr_layer_shell_v1` | 桌面壳自身 | ✅ |

> 现有 `compositor-native/protocols/` 已实现其中大部分，**可作为 Rust 版的协议语义参照**（不是代码复用）。

### 8.3 渲染

GLES2 直连（对应现 `renderer.c`），**不用 wgpu**：无 GPU 栈依赖、二进制小、与 GBM/EGL 天然契合。
Iced 侧由 wgpu 自行选择后端，与合成器渲染互不干扰。

### 8.4 后端抽象

```rust
pub trait OutputBackend {
    fn connectors(&self) -> Vec<Connector>;
    fn commit(&mut self, fb: FrameBuffer) -> Result<()>;
    fn page_flip(&mut self) -> Result<()>;
}

pub struct DrmBackend { ... }        // WJZKernel 直连（唯一正式目标）
pub struct HeadlessBackend { ... }   // 软渲染到内存，供单元测试/CI 用
```

> `HeadlessBackend` 仅用于**测试**，不是第二个运行目标。
> 是否需要 `NestedBackend`（跑在普通 Wayland 合成器内以加速迭代）→ **见 §16 待确认 Q2**。

---

## 9. 桌面壳（Iced）

### 9.1 组件映射

| 旧 C 组件 | 新 Rust 模块 | 说明 |
|-----------|-------------|------|
| `panel.c` | `shell/panel/` | 顶栏：时钟/电池/托盘，**鼠标可点** |
| `launcher.c` | `shell/launcher/` | 应用网格 + 搜索 + 右键菜单 |
| `app-launcher.c` | `shell/launcher/animation.rs` | 60fps 粒子启动动画（5 阶段 600ms） |
| `nav-bar.c` | `shell/navbar/` | 底栏 — **桌面默认隐藏**，触屏设备启用 |
| `quick-settings.c` | `shell/quicksettings/` | Wi-Fi/蓝牙/亮度/音量 |
| `capsule.c` | `shell/capsule/` | Dynamic Island 胶囊（10+ 状态） |
| `notification.c` / `notification-center.c` | `shell/notification/` | 通知 + 通知中心 |
| `lock-screen.c` | `shell/lockscreen/` | 锁屏 |
| `tray.c` | `shell/tray/` | 系统托盘 |
| `search-overlay.c` | `shell/search/` | 全局搜索 |
| `dialog.c` | `shell/dialog/` | 对话框系统 |
| `screen-settings.c` | `shell/screensettings/` | 屏幕设置 |
| `ai-backend.c` | `shell/ai/` | OpenAI Function Calling |
| `mpris/charging/recording-monitor.c` | `shell/monitors/` | 状态监控 |
| `app-manager.c` | `shell/appmanager/` | 三源应用管理 |

### 9.2 以电脑为中心的响应式

```
断点          宽度        布局
─────────────────────────────────────────────
desktop-xl    ≥ 2560px    多显示器、任务栏、窗口自由浮动
desktop       ≥ 1440px    标准桌面，鼠标键盘优先
laptop        ≥ 1024px    单窗口最大化、紧凑顶栏
tablet        ≥ 768px     触屏优先、底栏启用
phone         < 768px     全屏单应用、手势导航
```

顶栏高度、图标尺寸、间距、胶囊宽度均随断点变化；
输入优先级：`Pointer` > `Touch` > `Gesture`（当前是 Touch 优先，需反转）。

---

## 10. 设置应用（Rust，仿 ClassIsland 视觉）

### 10.1 视觉参照（只看不抄）

ClassIsland 设置界面特征，**全部自写代码，保持 MIT**：

- 左侧**分组导航**：分组标题 + 图标条目，选中态高亮
- 右侧**页面容器**：标题 + 描述 + 卡片列表
- **卡片条目行**：左图标 → 标题（主）+ 副标题（次）→ 右侧控件（开关/滑块/值/箭头）
- 分组之间留白分隔，**圆角卡片**、轻阴影
- Fluent/Mica 质感、系统主题色自适应

> ⚠️ ClassIsland 是 **GPL v3**。其 `.axaml`/`.xaml`/C# 源码**一律不得复制**。
> 只允许参照截图与交互模式，实现完全自写。

### 10.2 页面结构

```
设置
├── 系统
│   ├── 显示        ├── 声音        ├── 电源
│   ├── 存储        ├── 网络        ├── 蓝牙
│   └── 关于
├── 个性化
│   ├── 主题（强调色/深浅/壁纸）
│   ├── 桌面与任务栏
│   ├── 字体
│   └── 动画与效果
├── 应用
│   ├── 已安装应用  ├── 默认应用    ├── 权限
│   └── 启动项
├── 安全
│   ├── 用户与密码  ├── 防火墙      ├── VPN
│   └── 加密
└── AI
    ├── 助手配置（endpoint/model/key）
    └── Function Calling 权限
```

**设置项写入路径**：`wjz-settings` → `wjz-services` (`svc_*`) → `wjz-hal` / `wjz-ipc` → 系统。

---

## 11. 应用层与 sys-services 抽取

### 11.1 关键现状（阻塞 legacy 迁移）

```
apps/meson.build:
  static_library('system-services', files('../shell/system-services.c'), ...)
```

**`apps/` 依赖 `shell/system-services.c`。若 `shell/` 直接搬进 `legacy/`，apps 会断链。**

### 11.2 解决方案：抽为独立模块

`shell/system-services.{c}` → `modules/sys-services/`

实测属性（已核对）：

| 项 | 值 |
|----|-----|
| 行数 | 630 |
| 导出 `svc_*` 函数 | 147 |
| GTK/GLib 调用 | **0**（`#include <gtk/gtk.h>` 是多余的） |
| 依赖 | `wjz_hal_*` / `wjz_ipc_*`（48 处） |
| `system()` 调用 | 2 → 改走 `wjz_hal_exec` |

→ 抽出后是一个**纯 C、无 GUI 依赖**的库，Rust 侧可直接 FFI 调用，不拖 GTK 进 Iced 进程。

### 11.3 消费者

- `apps/`：43 处 `svc_*` 调用 → 改为 `#include <sys-services/system-services.h>`
- Rust `wjz-services` crate：FFI 封装同一批 `svc_*`
- `legacy/shell/`：搬走前先完成上述解耦

---

## 12. legacy 迁移

| 源 | 去向 | 处置 |
|----|------|------|
| `shell/` | `legacy/shell/` | 前置：`system-services` 抽出（§11）；从顶层 meson 移除 |
| `compositor/` | `legacy/compositor/` | 从顶层 meson 移除（wlroots 方案，弃用） |
| `compositor-native/` | `legacy/compositor-native/` | 从顶层 meson 移除；**保留作 Rust 合成器的协议语义参照** |
| `apps_ui/` | `legacy/apps_ui/` | 本就未参与构建，纯搬家 |
| `shell/boot-animation/` | `legacy/shell/boot-animation/` | 与 shell 同去；若需要，Rust 版后续补 |

**legacy 内代码不再编译**，但保留可读性（README 说明为何冻结）。
顶层 `meson.build` 中 `subdir('shell')`、`subdir('compositor*')` 删除。

---

## 13. 构建体系

### 13.1 双轨

| 侧 | 工具 | 入口 |
|----|------|------|
| C（内核 + 模块 + apps） | Meson + Ninja | `meson.build` |
| Rust（合成器 + 桌面 + 设置） | Cargo | `Cargo.toml` |

顶层 `build.sh` / `build.bat` 统一编排：

```bash
#!/usr/bin/env bash
# build.sh — 一键构建 C + Rust
set -e
meson setup build --prefix=/usr ${MESON_ARGS}
meson compile -C build
cargo build --release --target x86_64-unknown-linux-gnu
```

### 13.2 模块开关（meson_options.txt）

```meson
option('linux_compat',   type: 'boolean', value: true)
option('module_hal',      type: 'boolean', value: true)
option('module_ipc',      type: 'boolean', value: true)
option('module_sys_services', type: 'boolean', value: true)
option('module_wpk',      type: 'boolean', value: true)
option('module_apps',     type: 'boolean', value: true)
option('legacy_shell',    type: 'boolean', value: false)   # legacy 不再构建
```

### 13.3 开发环境（Windows + WSL）

| 环境 | 用途 |
|------|------|
| **Windows** | 写代码。VS Code / rust-analyzer + clangd（`compile_commands.json`） |
| **WSL (Ubuntu)** | 编译。装 `gcc meson ninja pkg-config` + GTK4 等依赖 + `rustup` |
| **QEMU + WJZKernel** | 图形验证。WSL 无 DRM master，**合成器只能在这里看效果** |

WSL 里可跑：编译、单元测试、`cargo test`、headless 渲染测试。
WSL 里跑不了：DRM/KMS 合成器、真实显示输出。

---

## 14. 分阶段实施计划

| 阶段 | 内容 | 产出 | 验收 |
|------|------|------|------|
| **P0** 基线 | WSL 装工具链，跑通现有 meson 构建 | 绿色构建基线 | `meson compile -C build` 通过 |
| **P1** 改名 | `WJZKernel` → `WJZKernel`（§6） | 内核改名完成 | 内核编译 + QEMU 启动 |
| **P2** 重组 | 目录重组 + `legacy/` 迁移 + `sys-services` 抽取 | 结构就位，行为不变 | 全量构建绿；apps 仍能链接 `svc_*` |
| **P3** 开关 | 每模块 meson option + include 路径收敛（R1/R2） | 可裁剪构建 | 关掉 hal/ipc/apps 仍能编译 |
| **P4** FFI | Rust workspace 骨架 + `wjz-ipc`/`wjz-hal`/`wjz-services` | Rust 能调通 `svc_*` | `cargo test` 通过 |
| **P5** 合成器 MVP | DRM + GBM + GL + protocols → 跑通一个 Wayland 客户端 | QEMU 内出图 | GTK4 应用可启动 |
| **P6** 桌面壳 MVP | Iced：顶栏 + 启动器 + 窗口列表 + 响应式断点 | 可用桌面 | 能启动/切换应用 |
| **P7** 设置 | `wjz-settings`，仿 ClassIsland 视觉 | 设置可改系统配置 | 改动生效并持久化 |
| **P8** 功能对齐 | capsule / notification / lock-screen / quick-settings / search / AI | 与旧 shell 功能持平 | 逐项对照 `README` 功能表 |
| **P9** 收尾 | ISO 打包、文档、删除评估 | 可安装镜像 | QEMU 启动进桌面 |

**依赖链**：P1 → P2 → P3 → P4 → P5 → P6 → P7 → P8 → P9
P0 独立先行；P7 依赖 P4 但不依赖 P6（设置可先于壳完成）。

---

## 15. 风险

| 级别 | 风险 | 说明 | 缓解 |
|------|------|------|------|
| 🔴 | **linux-compat 跑不动 GTK4** | 现仅 ~150 个 syscall + 简易 virtfs。GTK4 需要 glibc、fontconfig、DBus、wayland-client、xkbcommon… | 需先做一次可行性 spike；或 apps 最终也需 Rust 化（与 D8 冲突） |
| 🔴 | **WSL 无法验证图形** | 合成器只能在 QEMU/WJZKernel 迭代，反馈周期长 | 见 §16 Q2（是否加 NestedBackend）；加强 headless 单测 |
| 🟠 | **自研合成器协议面大** | GTK4 客户端要求的协议集合庞大，易漏 | 以 `legacy/compositor-native/protocols/` 为语义清单逐条对照 |
| 🟠 | **改名影响面** | `wjz_` → `WJZKernel_` 涉及内核全部源文件 | 脚本批量替换 + 编译兜底，单独成一个 commit |
| 🟡 | **`build/` 陈旧** | meson-log 显示源在 `/media/wjz/1TB/wjzos`（Ubuntu 22.04），路径已失效 | P0 删除重建 |
| 🟡 | **ClassIsland GPL 边界** | 视觉可以仿，代码不能抄 | 评审时检查是否有其 XAML/资源/字体被引入 |
| 🟡 | **Iced 多窗口** | 桌面壳需要多窗口（弹窗、菜单、覆盖层） | P6 前先验证 Iced 多窗口能力 |

---

## 16. 待你确认的问题

| # | 问题 | 我的建议 |
|---|------|---------|
| **Q1** | **Wayland 协议层用 `wayland-rs` 官方 crate，还是连 wire protocol 都自己写？** 「纯 Rust 自研」的边界在哪——自研指合成器逻辑（不用 wlroots），还是连协议库也自研？ | **用 `wayland-rs`**（官方 crate，`wl_list`/对象模型都安全封装），自研的是合成器/WM/渲染逻辑。完全自研 wire 协议会重复造轮子且极易出协议 bug |
| **Q2** | **要不要 `NestedBackend`**（跑在普通 Wayland 合成器内，如 `weston`/`sway`）？你定了「只跑 WJZKernel」，但 WSL 里看不到 DRM，P5–P8 每次改动都要进 QEMU，迭代很慢 | **建议加**。它不是第二运行目标，只是**开发加速器**，用 `--features nested` 关掉即可。能让你在 WSL 里直接看桌面 |
| **Q3** | **内核符号前缀是否连带 `wjz_` → `WJZKernel_`？** 目录改名是确定的；符号前缀涉及内核全部源文件 + linux-compat | **建议改**。当前内核 `wjz_ipc_*` 与 wjzipc 的 `wjz_ipc_*` 已撞命名空间，改完内核域/用户态域彻底切开 |
| **Q4** | **linux-compat 的强化算不算本阶段范围？** D8 决定 apps 不重写，但 GTK4 能否在现役 linux-compat 上跑是未知数 | **建议 P0 后立刻做一个 spike**：在 QEMU 里用 linux-compat 跑一个最小 GTK4 程序，据结果决定是补 linux-compat 还是调整 D8 |
| **Q5** | **合成器渲染后端**：GLES2 直连（对应现 `renderer.c`）还是 wgpu？ | **GLES2 直连**。无额外 GPU 栈依赖、体积小、与 GBM/EGL 天然契合；wgpu 由 Iced 自己带就行 |
| **Q6** | **`apps_ui/`（29 个未构建的 UI 稿件）** 放 `legacy/` 还是留原地？ | **放 `legacy/apps_ui/`**，与旧 UI 稿件归一处 |

---

## 17. 确认后的第一步

P0（WSL 工具链 + 现有构建跑通）→ P1（`WJZKernel` 改名，独立 commit）→ P2（目录重组 + `sys-services` 抽取）。

前三个阶段**不引入任何新代码**，只做搬家与改名，构建保持全绿，风险最低。
