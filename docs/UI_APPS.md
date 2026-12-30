# WJZOS 图形应用分层（0.1.21 起）

目标：**桌面壳只做合成与生命周期，具体应用各自独立进程**；除设置、应用商店和终端外，带 UI 的应用不再随镜像内置，必须从应用商店服务器下载安装后才能运行。

## 目录

```
WJZKernel/
  gui.c / gui.h          GUI 显示合成服务 + 独立进程 launch / 包路径 / 启动请求接口
  gui_proto.h            显示列表协议与 GUI syscall 编号
  store.c                 内核 → Rust 商店的下载/落盘/运行胶水（wjz_save_file 等）
  settings_core.c/.h      设置数据模型与配置读写（无 UI）
  shell.c                 终端；browser / settings / store 命令启动独立进程应用

WJZKernel/ruststore/src/
  ffi.rs                  桌面/内核共享的 FFI 清单
  ui.rs                   共享绘图原语、时钟、Geo、AppDef/APPS、通用顶栏
  apps/
    mod.rs                应用注册表（APP_* / APPS / Dock 几何；DOCK_SLOTS=6）
    files.rs              文件应用（独立进程）
    notes.rs              备忘录应用（独立进程）
    calc.rs               计算器应用（独立进程）
    store.rs              应用商店图形界面（独立进程，清单与安装包只来自服务器）
  desktop/
    mod.rs                桌面壳：Desk 状态、生命周期、输入路由、主循环
    wallpaper.rs          壁纸
    chrome.rs             菜单栏、6 槽 Dock、桌面图标、菜单、关于/快捷键
    switcher.rs           台前调度（入口已停用，保留空实现避免触发）
    control_center.rs     控制中心（关闭当前/后台/全部软件、回到桌面）
    anim.rs               启动/回桌面（缩放动画已停用，改为立即切换）

userapps/
  src/lib.rs              files / notes / calc / store 的 Rust 用户态入口
  src/apps/mod.rs         与桌面共享同一套 apps 源文件（path include）
  src/store_core.rs       用户态商店：/store/index 取清单、/store/<id>.elf 下载并校验 ELF
build-test/user/
  wjz_gui_client.c/.h     用户态显示列表客户端 + syscall 封装
  settings_app.c          设置页（系统内置）
  browser_app.c           浏览器（独立进程，由 shell `browser` 启动）
  store_pkg.c             512KB 商店下载缓冲
```

## 运行与分发约定

1. **内置**：`settings.elf`、`store.elf` 放在 initrd `/pkg/ui/`；终端是桌面退出后的内核 shell。
2. **商店分发**：`files`、`notes`、`calc`、`browser` 以及 `sysinfo`、`hello`、`vm` 放在服务器 `wwwroot/store/`，由 `reg_server.py` 的 `/store/index` 和 `/store/<id>.elf` 提供。
3. 文件/备忘录/计算器从桌面或菜单点击时，如果 `/mnt/apps/<id>.elf`（或 `/tmp/<id>.elf`）不存在，会直接打开应用商店；在商店点「运行」后由 `wjz_gui_request_app` 通知桌面壳切到对应进程。
4. 浏览器安装后通过终端 `browser <URL>` 启动，由 `wjz_gui_run_standalone_pkg(5, "browser", arg)` 从已安装包路径执行。
5. 应用进程通过显示列表提交画面、从 GUI 服务读取鼠标/键盘事件；桌面壳只负责合成前台应用并叠加控制中心胶囊。
6. `WJZKERNEL_SYS_SAVE_FILE` 按实际长度从内核堆临时分配缓冲（上限 512KB），写盘后逐字节读回校验；GUI 安装包约 240KB，能持久化到 `/mnt/apps/`。

## 稳定最小桌面（本轮约定）

- 不启用启动/回桌面缩放动画：`start_launch_anim` 立即切换并启动进程，`start_home_anim` 立即重画桌面。
- 停用台前调度：Dock 为 6 个应用槽；菜单、快捷键、应用顶栏中间的 `···` 和 Home 上滑都不再打开调度器；控制中心底部只保留「关闭全部软件」「回到桌面」。
- 保留：桌面图标、Dock、菜单栏、应用启动/关闭、后台应用切换、控制中心、设置页。
- `store.rs` 在鼠标点击后主动复位按下沿，避免弹窗用 Enter 关闭后吞掉松开事件，导致下一次点「运行」无响应。