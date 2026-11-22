# WJZOS Native Compositor

**自研 Wayland 合成器 — 不依赖 wlroots**

直接使用 libwayland-server + libdrm + libgbm + libinput + EGL/GLES2 实现完整的 Wayland 合成器。

## 架构

```
┌─────────────────────────────────────────────────────────────┐
│                    WJZOS Native Compositor                   │
│                                                             │
│  ┌──────────┐  ┌──────────┐  ┌──────────┐  ┌──────────┐   │
│  │ DRM/KMS  │  │ libinput │  │ Wayland  │  │  GLES2   │   │
│  │ 显示输出  │  │ 输入设备  │  │ 协议层    │  │ 合成渲染  │   │
│  └────┬─────┘  └────┬─────┘  └────┬─────┘  └────┬─────┘   │
│       │              │              │              │         │
│  ┌────┴──────────────┴──────────────┴──────────────┴──────┐ │
│  │              compositor.h (核心数据结构)                 │ │
│  └───────────────────────────────────────────────────────┘ │
└─────────────────────────────────────────────────────────────┘
          │
          │ /dev/dri/card0  (DRM)
          │ /dev/input/*    (libinput)
          │ wayland-0       (Wayland socket)
          │
┌─────────┴─────────────────────────────────────────────┐
│                    硬件 / 内核                          │
│  PinePhone: Allwinner A64 (Mali-400 MP2)              │
│  Display: 720x1440 IPS, MIPI-DSI                      │
│  Touch: Goodix GT917S                                  │
└────────────────────────────────────────────────────────┘
```

## 文件结构

```
compositor-native/
├── main.c                  # 入口: 参数解析, 信号处理, 主循环
├── compositor.h            # 核心数据结构 (所有子系统共享)
├── meson.build             # 构建配置
│
├── drm/
│   ├── drm.c               # DRM/KMS: 设备打开, connector/CRTC, page flip
│   └── gbm.c               # GBM: 缓冲区分配, surface 管理
│
├── render/
│   └── egl.c               # EGL/GLES2: 上下文, shader, 纹理上传, 合成
│
├── input/
│   └── input.c             # libinput: 键盘/触摸/指针事件处理
│
├── protocol/
│   └── xdg_shell.c         # Wayland 协议: wl_compositor, wl_shm, xdg_wm_base, wl_seat
│
├── wm/
│   └── window_manager.c    # 窗口管理: 焦点, 层叠, surface 生命周期
│
└── config/
    └── compositor.json     # 配置文件
```

## 与 wlroots 方案的对比

| 特性 | wlroots 方案 | 自研方案 |
|------|-------------|---------|
| 依赖 | wlroots, wayland-server, libdrm... | wayland-server, libdrm, libgbm, libinput, EGL |
| 代码量 | ~1800 行 (我们的) + wlroots ~10万行 | ~1800 行 (全部自研) |
| 控制力 | 通过 wlroots API 间接控制 | 直接控制所有硬件 |
| 学习曲线 | 需要理解 wlroots 架构 | 需要理解 DRM/GBM/EGL/Wayland 底层 |
| 渲染 | wlroots 场景图自动合成 | GLES2 手动合成 |
| 输入 | wlroots 自动分发 | libinput 直接处理 |

## 核心模块说明

### DRM/KMS (`drm/drm.c`)

直接操作 `/dev/dri/card0`:
- `drmModeGetResources()` — 枚举硬件
- `drmModeGetConnector()` — 检测显示器
- `drmModeSetCrtc()` — 模式设置 (分辨率/刷新率)
- `drmModePageFlip()` — 双缓冲切换 (VSync)
- `drmModeAddFB2()` — 创建 framebuffer

### GBM (`drm/gbm.c`)

GPU 缓冲区管理:
- `gbm_create_device()` — 从 DRM fd 创建 GBM 设备
- `gbm_surface_create()` — 创建渲染目标 (双缓冲)
- `gbm_surface_lock_front_buffer()` — 获取渲染完成的帧
- `gbm_surface_release_buffer()` — 释放已显示的帧

### EGL/Renderer (`render/egl.c`)

GPU 渲染管线:
- EGL 初始化 (Display → Config → Context)
- GLES2 shader 编译 (顶点 + 片段)
- SHM buffer → GPU 纹理上传
- 多 surface alpha 合成 (painter's algorithm)

### 输入 (`input/input.c`)

libinput 事件处理:
- 设备发现 (keyboard/touch/pointer)
- 键盘事件 → xkb 状态机
- 触摸事件 → 手势识别
- 指针事件 → 光标移动

### Wayland 协议 (`protocol/xdg_shell.c`)

最小可用协议实现:
- `wl_compositor` — 创建 surface
- `wl_shm` — 共享内存缓冲区
- `wl_surface` — attach/damage/commit
- `xdg_wm_base` — 窗口管理
- `wl_seat` — 输入设备

## 构建

```bash
# 安装依赖 (Arch Linux)
pacman -S wayland wayland-protocols libdrm mesa libinput libxkbcommon json-glib

# 构建
meson setup build
ninja -C build

# 运行
./build/wjzos-compositor-native
```

## 测试

```bash
# 在现有 Wayland 合成器中嵌套运行
WAYLAND_DISPLAY=wayland-0 ./build/wjzos-compositor-native

# 设置环境变量运行 GTK4 应用
export WAYLAND_DISPLAY=wayland-0  # 使用合成器的 socket
gtk4-demo
```

## 开发状态

### ✅ 已完成
- [x] DRM/KMS 输出管理
- [x] GBM 双缓冲
- [x] EGL 上下文管理
- [x] GLES2 合成 shader
- [x] libinput 事件处理
- [x] wl_compositor / wl_shm / wl_surface
- [x] xdg_wm_base / xdg_surface / xdg_toplevel
- [x] wl_seat (keyboard)
- [x] 帧调度 (请求式渲染)

### 🔲 待完成
- [ ] 完整的 SHM buffer 生命周期 (pool resize, format negotiation)
- [ ] DMA-BUF 支持 (零拷贝, 用于视频播放)
- [ ] wl_keyboard keymap/modifiers 发送
- [ ] wl_pointer (光标, 按钮, 轴)
- [ ] wl_touch (触摸事件转发)
- [ ] xdg_toplevel 完整状态 (maximize, fullscreen, minimize, close)
- [ ] xdg_popup (弹出菜单)
- [ ] wl_subcompositor (子 surface)
- [ ] Layer shell (状态栏, 通知)
- [ ] 手势引擎 (边缘滑动, 捏合, 惯性滚动)
- [ ] 窗口动画 (打开/关闭/切换)
- [ ] DPMS 自动关闭/唤醒
- [ ] 屏幕旋转
- [ ] DRM overlay plane (硬件合成, 优化性能)

## 关键设计决策

### 为什么不用 wlroots?

1. **完全控制** — 所有代码都是我们维护的
2. **精简** — 只实现需要的功能
3. **学习** — 深入理解 DRM/GBM/EGL/Wayland 底层
4. **无外部依赖** — 减少供应链风险

### 为什么用 GLES2 而不是 Vulkan?

PinePhone 的 Mali-400 MP2 只支持 OpenGL ES 2.0，不支持 Vulkan。

### 为什么用 painter's algorithm 而不是 scene graph?

简化实现。后续可以升级为:
1. DRM overlay plane (硬件合成, 零 GPU 开销)
2. 简单 scene graph (只合成变化的区域)

## 参考

- [Wayland Book](https://wayland-book.com/)
- [DRM/KMS 文档](https://drm.pages.freedesktop.org/drm/)
- [libinput 文档](https://wayland.freedesktop.org/libinput/doc/latest/)
- [EGL 规范](https://www.khronos.org/egl)
- [wlroots 源码](https://gitlab.freedesktop.org/wlroots/wlroots) (参考实现)
