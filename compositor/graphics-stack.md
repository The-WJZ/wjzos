# WJZOS 自研图形栈

## 整体架构

```
┌─────────────────────────────────────────────────────────────┐
│                        应用层                                │
│  GTK4/libadwaita 应用   Waydroid   Wine   VTE 终端          │
└──────────────────────┬──────────────────────────────────────┘
                       │ Wayland 协议
┌──────────────────────┴──────────────────────────────────────┐
│                 wjzos-compositor (自研)                       │
│  ┌────────┐ ┌────────┐ ┌────────┐ ┌──────┐ ┌───────────┐  │
│  │xdg-shell│ │layer-  │ │foreign │ │input │ │  gesture  │  │
│  │(窗口)   │ │shell   │ │toplevel│ │dispatch│ │  engine  │  │
│  │        │ │(覆盖层) │ │(任务栏)│ │      │ │(触摸手势) │  │
│  └────────┘ └────────┘ └────────┘ └──────┘ └───────────┘  │
│  ┌──────────────────────────────────────────────────────┐  │
│  │              wlroots 0.18 核心                        │  │
│  │  ┌─────────┐ ┌──────────┐ ┌────────┐ ┌───────────┐  │  │
│  │  │Renderer │ │Allocator │ │Backend │ │Scene Graph│  │  │
│  │  │(GLES2)  │ │(GBM)     │ │(DRM)   │ │(合成)     │  │  │
│  │  └─────────┘ └──────────┘ └────────┘ └───────────┘  │  │
│  └──────────────────────────────────────────────────────┘  │
└──────────────────────┬──────────────────────────────────────┘
                       │
┌──────────────────────┴──────────────────────────────────────┐
│                    内核驱动层                                 │
│  ┌──────────┐ ┌──────────┐ ┌──────────┐ ┌───────────────┐  │
│  │DRM/KMS   │ │libinput  │ │Mesa      │ │ GPU 驱动      │  │
│  │(显示控制) │ │(输入设备) │ │(EGL/GLES)│ │(lima/panfrost)│  │
│  └──────────┘ └──────────┘ └──────────┘ └───────────────┘  │
└──────────────────────┬──────────────────────────────────────┘
                       │
┌──────────────────────┴──────────────────────────────────────┐
│                    硬件层                                    │
│  示例: Allwinner A64 / RK3399 / x86_64 + Mesa                │
│  Display: 720x1440 IPS LCD, MIPI-DSI                        │
│  Touch: Goodix GT917S capacitive touch                       │
└─────────────────────────────────────────────────────────────┘
```

## 各层职责

### 1. DRM/KMS (内核模式设置)

**作用**: 直接控制显示硬件 — 分辨率、刷新率、帧缓冲切换。

```
/dev/dri/card0
  ├── CRTC (显示控制器) — 实际扫描输出
  ├── Connector (物理接口) — MIPI-DSI 连接屏幕
  ├── Encoder (编码器) — 信号编码
  └── Framebuffer (帧缓冲) — 像素数据
```

**工作流程**:
1. `drmModeGetResources()` — 枚举硬件能力
2. `drmModeGetConnector()` — 检测屏幕连接
3. `drmModeSetCrtc()` — 绑定帧缓冲到显示控制器
4. `drmModePageFlip()` — 双缓冲切换 (VSync 同步)

### 2. GBM (Generic Buffer Management)

**作用**: GPU 缓冲区分配。DRM 需要物理内存的句柄，GBM 提供这个抽象。

```
gbm_device  ← 从 DRM fd 创建
  └── gbm_surface ← 渲染目标 (双缓冲)
       └── gbm_bo (buffer object) ← 每帧的实际像素缓冲
```

**关键操作**:
- `gbm_surface_lock_front_buffer()` — 获取渲染完成的帧
- `gbm_surface_release_buffer()` — 释放已显示的帧

### 3. EGL / OpenGL ES 2.0

**作用**: GPU 渲染 API。应用和合成器都通过 GLES2 绘制。

```
EGLDisplay (连接 GPU)
  └── EGLConfig (像素格式: ARGB8888)
       └── EGLContext (OpenGL 状态机)
            └── EGLSurface (渲染目标, 绑定到 GBM)
```

**渲染管线**:
1. 纹理上传 (客户端窗口内容 → GPU 纹理)
2. 着色器处理 (顶点变换、片段着色)
3. 混合 (alpha compositing)
4. 输出到帧缓冲

### 4. wlroots (合成器框架)

**作用**: 封装 DRM/GBM/EGL/libinput/Wayland 协议，提供高层 API。

**我们使用的 wlroots 模块**:

| 模块 | 功能 |
|------|------|
| `wlr_backend` | 自动检测 DRM/Wayland/X11 后端 |
| `wlr_renderer` | GLES2 渲染抽象 |
| `wlr_allocator` | 缓冲区分配 (GBM 或 shm) |
| `wlr_scene` | 场景图 — 自动合成窗口树 |
| `wlr_output` | 显示输出管理 |
| `wlr_seat` | 输入设备统一管理 |
| `wlr_xdg_shell` | XDG 窗口协议 |
| `wlr_layer_shell` | 覆盖层协议 (状态栏) |
| `wlr_cursor` | 光标/触摸坐标管理 |

### 5. Wayland 协议层

**应用 ↔ 合成器的通信协议**:

| 协议 | 用途 | 使用者 |
|------|------|--------|
| `xdg-shell` | 窗口创建/管理 | 所有 GTK4 应用 |
| `wlr-layer-shell` | 覆盖层 (状态栏/通知) | wjzos-shell |
| `foreign-toplevel` | 任务切换列表 | wjzos-shell |
| `presentation-time` | 帧同步 | 视频播放器 |
| `screencopy` | 截屏 | 截屏工具 |
| `gamma-control` | 色温调节 | 护眼模式 |
| `idle-inhibit` | 防止屏幕关闭 | 视频通话 |
| `data-device` | 剪贴板 | 所有应用 |
| `primary-selection` | 选中即复制 | 终端 |

### 6. wjzos-compositor (自研)

**在 wlroots 之上，我们实现**:

- **窗口策略**: 手机全屏优先，不支持自由浮动
- **手势引擎**: 边缘滑动导航，长按/双击检测
- **电源管理**: DPMS 自动关闭/唤醒
- **配置系统**: JSON 配置文件
- **Shell 集成**: layer-shell 承载 wjzos-shell UI

## 与原 Sway 方案的对比

```
原方案 (Sway):
  Sway (第三方合成器)
    → swaymsg (IPC 控制)
    → wjzos-shell (GTK4, 被动响应)
    → 应用

新方案 (自研):
  wjzos-compositor (自研)
    → 直接集成手势/电源/旋转
    → wjzos-shell (GTK4, 通过 layer-shell 深度集成)
    → 应用
```

**优势**:
1. **完全控制** — 合成器代码 100% 我们维护
2. **手势原生** — 不需要 sway-gestures 插件
3. **电源管理** — 直接控制 DPMS，不需要 swayidle
4. **精简** — ~1600 行 C 代码 vs Sway ~10 万行
5. **手机优化** — 全屏策略、触摸优先、无装饰

## 渲染流程 (每帧)

```
1. VSync 中断
   ↓
2. DRM page_flip 回调触发
   ↓
3. wlr_scene 遍历场景树
   ├── 背景层 (layer-shell background)
   ├── 应用层 (xdg-shell toplevels)
   ├── 顶部栏 (layer-shell top)
   ├── 通知层 (layer-shell overlay)
   └── 光标层
   ↓
4. 每层: 绑定纹理 → 设置混合模式 → GLES2 绘制
   ↓
5. GBM surface lock → DRM page_flip
   ↓
6. 客户端收到 wl_callback.done → 准备下一帧
```

## 内存/性能预算 (低端设备参考)

| 指标 | 目标 |
|------|------|
| 合成器内存 | < 15 MB |
| 单帧合成时间 | < 16ms (60fps) |
| 触摸延迟 | < 50ms |
| 启动时间 | < 2s (不含开机动画) |
| GPU 显存占用 | < 32 MB |
