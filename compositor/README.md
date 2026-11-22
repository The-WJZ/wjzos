# WJZOS Compositor

自研 Wayland 合成器，替代 Sway 作为 WJZOS 的显示服务器。

## 架构

```
┌─────────────────────────────────────────────────────────┐
│                    WJZOS Compositor                      │
│                                                         │
│  ┌──────────┐  ┌──────────┐  ┌──────────┐  ┌─────────┐│
│  │ DRM/KMS  │  │ libinput │  │ Wayland  │  │ Gesture ││
│  │ Backend  │  │  Input   │  │ Protocols│  │ Engine  ││
│  └────┬─────┘  └────┬─────┘  └────┬─────┘  └────┬────┘│
│       │              │              │              │     │
│  ┌────┴──────────────┴──────────────┴──────────────┴──┐ │
│  │              wlroots Core Library                   │ │
│  │  ┌─────────┐ ┌──────────┐ ┌──────────┐           │ │
│  │  │ Renderer│ │ Allocator│ │  Scene   │           │ │
│  │  │ (GLES2) │ │  (GBM)   │ │  Graph   │           │ │
│  │  └─────────┘ └──────────┘ └──────────┘           │ │
│  └───────────────────────────────────────────────────┘ │
│       │                                                 │
│  ┌────┴───────────────────────────────────────────────┐ │
│  │                Wayland Protocols                    │ │
│  │  xdg-shell    — 应用窗口                            │ │
│  │  layer-shell  — 状态栏/通知/覆盖层                   │ │
│  │  foreign-toplevel — 任务切换                        │ │
│  │  presentation-time — 帧同步                         │ │
│  │  screencopy   — 截屏                                │ │
│  │  gamma-control — 色温/护眼                          │ │
│  └───────────────────────────────────────────────────┘ │
└─────────────────────────────────────────────────────────┘
          │
          │ Wayland socket
          │
┌─────────┴─────────────────────────────────────────────┐
│               WJZOS Shell (GTK4/libadwaita)            │
│  ┌────────┐ ┌─────────┐ ┌──────────┐ ┌─────────────┐ │
│  │ Panel  │ │ Launcher│ │ Nav Bar  │ │ Quick Set   │ │
│  └────────┘ └─────────┘ └──────────┘ └─────────────┘ │
│  ┌────────────┐ ┌──────────┐ ┌──────────────────┐    │
│  │ Lock Screen│ │ Notifica │ │ App Manager      │    │
│  └────────────┘ └──────────┘ └──────────────────┘    │
└───────────────────────────────────────────────────────┘
          │
          │ xdg-shell
          │
┌─────────┴─────────────────────────────────────────────┐
│                   手机应用 (GTK4)                       │
│  Terminal  Settings  Files  Calc  Clock  Store  ...   │
└───────────────────────────────────────────────────────┘
```

## 文件结构

```
compositor/
├── meson.build       # 构建配置
├── main.c            # 入口：参数解析、信号处理、启动
├── server.h          # 核心数据结构定义
├── server.c          # 合成器初始化、协议注册、主循环
├── output.c          # 显示输出管理 (DRM/KMS)
├── input.c           # 输入设备管理 (键盘、触摸、指针)
├── toplevel.c        # XDG 窗口管理 (xdg-shell)
├── layer_shell.c     # Layer shell (状态栏、通知)
├── gesture.c         # 触摸手势引擎
└── README.md         # 本文档
```

## 与 Sway 的差异

| 特性 | Sway | WJZOS Compositor |
|------|------|-----------------|
| 窗口布局 | 平铺/浮动 | 全屏优先 (手机) |
| 手势 | 无内置 | 边缘滑动、双击、长按 |
| 状态栏 | Waybar/wofi | wjzos-shell 内置 |
| 任务切换 | swaymsg | foreign-toplevel |
| 装饰 | 边框 | 无装饰 (全屏) |
| 电源管理 | swayidle | 内置 DPMS |
| 配置 | 文本 | JSON |
| 代码量 | ~100K 行 | ~2K 行 (精简) |

## 手势映射

| 手势 | 动作 |
|------|------|
| 左边缘右滑 | 返回 (Escape) |
| 右边缘左滑 | 返回 (Escape) |
| 底部上滑 | 主屏幕 (Super) |
| 顶部下滑 | 快速设置/通知 |
| 长按 | 上下文菜单 |
| 双击 | 唤醒/切换 |

## 依赖

- **wlroots** >= 0.18.0 (核心合成器库)
- **wayland-server** >= 1.22
- **wayland-protocols** >= 1.32
- **xkbcommon** >= 1.4
- **libinput** >= 1.22
- **libdrm** >= 2.4.118
- **gbm** (Mesa)
- **EGL/GLES2** (Mesa)
- **json-glib** (配置解析)
- **pixman** (像素操作)

## 构建

```bash
# 从项目根目录
meson setup build -Dprefix=/usr
ninja -C build
sudo ninja -C build install

# 或通过顶层构建
./build-phone.sh local
```

## 配置

`/etc/wjzos/compositor.json`:

```json
{
  "touch_border_threshold": 40.0,
  "tap_to_click": true,
  "pointer_accel": 0.3,
  "cursor_size": 24.0,
  "gestures": {
    "edge_swipe": true,
    "edge_width_px": 24,
    "swipe_threshold_px": 80,
    "long_press_ms": 500
  }
}
```

## 环境变量

| 变量 | 说明 |
|------|------|
| `WAYLAND_DISPLAY` | 自动设置 |
| `WLR_DRM_DEVICES` | DRM 设备路径 |
| `WLR_BACKENDS` | 后端优先级 (drm,wayland,x11) |
| `XKB_DEFAULT_LAYOUT` | 键盘布局 (默认: cn) |
| `XKB_DEFAULT_MODEL` | 键盘型号 (默认: pinephone) |

## 调试

```bash
# 启用 wlroots 日志
WLR_DEBUG=1 wjzos-compositor

# 在 sway (X11/Wayland) 中运行嵌套实例
WLR_BACKENDS=wayland wjzos-compositor

# 无头测试
WLR_BACKENDS=headless wjzos-compositor
```

## 后续开发

- [ ] DPMS 自动关闭/唤醒
- [ ] 锁屏集成
- [ ] 屏幕旋转 (加速度计)
- [ ] 多点触控手势
- [ ] HDR / 广色域
- [ ] VRR (可变刷新率)
- [ ] 自定义协议: wjzos-shell (shell ↔ compositor 通信)
