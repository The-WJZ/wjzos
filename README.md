# WJZOS

**自研手机操作系统** — 从引导到 Shell 全栈自研：自研微内核 `WJZKernel` + 自研合成器 + 自研 Shell，不依赖 Linux 内核。

> 最新版本文档以本节为准：当前版本为 **0.1.22**，发布状态见下方「0.1.22（2026-12-27）」一节；其余章节为历史记录，描述可能已过时。

```
  ╔═══════════════════════════════════╗
  ║         WJZOS v0.1.7              ║
  ║      Mobile Operating System      ║
  ╚═══════════════════════════════════╝
```

> **合并说明（2026-06-15）**：本仓库由 `wjzos_9th.zip`（基础版，148 文件）与 `wjzos_9th2.zip`（更新版，66 文件）合并而成。新版覆盖旧版中的同名文件，同时保留旧版独有的模块（apps、init、libwjz、compositor 等）。合并后共 152 个文件，含 9 个 bug 修复。

## 0.1.22（2026-12-27）

> 计划发布日期：2027-01-01。版本号取自 `WJZKernel/WJZKernel.h` 的 `WJZ_VERSION "0.1.22"`。

### 新特性

- **终端集成完整 CPython 3.15.3**：终端 `python` 命令，musl static-pie，标准库以 zip 随包附带，可直接跑脚本与 REPL。
- **应用商店扩容**：可下载安装的独立 ring-3 应用共 9 项（`build-test/reg_server.py` 的 `STORE_APPS`）：files（文件）、notes（备忘录）、calc（计算器）、browser（浏览器）、monitor（系统监视器，Rust）、keyboard（中文拼音虚拟键盘）、sysinfo、hello、vm。
  - 系统监视器 monitor：新增只读统计 syscall 48 取任务/内存快照；终端 `ps` 增加 RSS，新增 `top` 命令。
  - 中文拼音虚拟键盘 keyboard：无声调拼音 + 容错、中英切换、候选词点选、地球菜单，已 QEMU 端到端验证通过（你好 / 再见 / 容错 / 候选点选 / English 切换 / 退格 / 保存 / 重启持久化）。
- **7-Zip 25.01**：终端内 `7zz`（static PIE，已做 IRELATIVE→RELATIVE 重打），可压缩 / 列表 / 完整性测试 / 解压；CPython 逐文件 SHA-256 比对 ALL_MATCH。
- **内核与 ABI**：3 个新 syscall（48 / 49 / 50：COMMIT / FOCUS_GET / FOCUS_SET，虚拟键盘使用）；VFS 偏移写 / rename；linux_abi 接通 rename / mkdir / rmdir / unlink 等。
- **终端可点击交互**：`help` 命令名青色高亮可点击，点击自动填入输入行并回车执行；`ls` 目录项（含 `..`）蓝色可点击，点击自动执行 `cd`（含空格路径自动加引号回显）并清屏刷新列表；普通文件不触发；与桌面 / 键盘不冲突。改动：`WJZKernel/click.c`（新增）、`shell.c`、`console.c`、`term.c`、`WJZKernel.h`、`Makefile`、`build-test/kernel.sh`。
- **内置浏览器 v2**（`build-test/user/browser_app.c`）：主页、地址栏输入 + 回车导航（自动补 `http://`）、网页抓取与中英文渲染、页面内链接点击跳转、后退 / 前进 / 刷新、滚动（j/k）、错误页提示（DNS / 连接失败）；经应用商店 `store install browser` 安装。仍为纯文本浏览器（无 JS / CSS 布局 / 图片），非 200 状态码不可区分，公网 HTTP/HTTPS 未实测。
- **输入符号表修复**：`drivers/input.c` 两处 Shift 数字符号表顺序错误（`)!@#$%^&*(` → `!@#$%^&*()`），此前 USB/PS2 键盘 Shift+数字（`(` `)` `!` `@` 等）错位，现已实测 `python -c "print((1+2)*3)"` 输出 9。
- **第三方许可随包附带**：ISO 内 `/licenses/` 与 initrd `/licenses/` 携带 CPython PSF、GRUB GPL-3.0、libchewing / 7-Zip LGPL-2.1、OFL 字体、MIT 图标字体、GNU Unifont OFL-1.1 / GPLv2+ 字体例外等许可文本；内嵌点阵字体 `font_cjk.bin` 由 GNU Unifont 18.0.02 生成（脚本 `tools/genfont_open.py`）。

### 一键编译

```bash
# 在仓库根目录（Windows + MSYS2 / Git Bash）
bash build-test/oneclick.sh          # 增量编译：内核 → initrd → 混合 ISO
bash build-test/oneclick.sh clean    # 先 make clean
# 或双击 build-iso.bat（等价封装）
```

产物：`build-test/wjzos-0.1.22.iso`（同时复制到 `build/`）。

### QEMU 运行

```bash
qemu-system-x86_64 -M q35,usb=on -m 512 \
  -cdrom build-test/wjzos-0.1.22.iso \
  -device usb-kbd -device usb-tablet -serial stdio
```

- q35 必须带 `usb=on`，否则没有 USB 总线；键盘 / 指针分别挂 `usb-kbd` / `usb-tablet`。
- UEFI 启动需关闭 Secure Boot（`bootx64.efi` 未签名）。

### 下载与许可

- 发行包说明：[docs/RELEASE-0.1.22.md](docs/RELEASE-0.1.22.md)；第三方组件清单：[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)；许可全文：[licenses/](licenses/)。
- WJZOS 本体采用 MIT（[LICENSE](LICENSE)）；随包第三方组件的义务与文本见上述两份文件。

### 已知限制

- **Node.js 本版不交付**：用户已确认改用 **QuickJS 单线程脚本引擎**（终端 `quickjs [脚本.js | -e 表达式]`，initrd `/bin/quickjs`，商店可装 `store install quickjs`）。它是独立 JS 引擎，**不是 Node.js**，不含 Node 标准库/npm；示例 `/etc/hello.js` 已上机跑通。
- **Firefox / Gecko 未支持**：四道硬缺口仍成立，无运行证据（见 `worklines/firefox/REPORT-v2.md`、`worklines/firefox/REPORT-continue.md`）；用户已确认改为打磨自有内置浏览器。
- 内置浏览器 v7（图形化渲染引擎 + 真实图片解码，`build-test/user/browser_gfx.c`、`img_decode.c`、内核 `OP_IMG` syscall）：页面内联/外链 CSS 达阈值时启用独立图形化布局管线（不是写死页面/贴图）：解析 1400 节点 DOM 与三档特指度 CSS（@media 1024×768、var() 展开），实现块/行内/flex 行/absolute/fixed 布局、min-height/max-height 夹紧、z-index 层叠排序（含子元素继承）、圆角矩形/半透明混色(rgba)/线性渐变/边框环、input 占位文字、图标（放大镜/麦克风/相机/微软四色方块，识别内联 SVG 尺寸盒）、位图经内核 `OP_IMG` 合成真实绘制；`img_decode.c` 修复 6 处 JPEG baseline 缺陷（DHT 按表内位置排序再映射符号、EXTEND 负数公式、AC 按 zigzag 序反量化、ZRL 推进 16、YCbCr→RGB 系数、PNG 输出区间映射），支持 4:4:4 / 4:2:0 baseline JPEG（含 DCT 域缩放输出 ≤0.5s）、PNG/BMP。单 QEMU 实测 `https://cn.bing.com/`：主文档 222,501 B + 外链 CSS 14,708 B + 资源 1,194 B + 壁纸 JPEG 185,571 B 共 4 笔请求全部经真实 HTTP/2（h2=1、无回退/失败）取回；截图可见真实雪山壁纸全屏、顶部四色方块 logo 与白字导航（图片/视频/翻译/地图/学术）、居中白色圆角搜索框（占位“输入搜索词”+麦克风/放大镜图标）、国内版/国际版与 TLS1.3 证书链已校验横幅；点击“图片”导航→302→200 新页面经 HTTP/2 渲染（地址栏同步）、后退/前进再次经 HTTP/2 并恢复图形化首页/第二页。边界（如实）：未达 Safari 级还原度；圆角裁剪/overflow 裁剪/滚动/box-shadow/粗体字重/grid/float/伪类/SVG 路径未实现；必应首页仍有零星斜线点阵残影、搜索框右侧“?”残影，首屏之下的热点卡片与底栏未呈现；progressive JPEG(SOF2)/WebP/AVIF/GIF/12bit/算术编码不支持；同步单线程加载，节点上限 1400。
- 内置浏览器 v6（TLS1.3 + 真实 HTTP/2 + HPACK 完整化 + CSS/JS 增强）：TLS 1.3/1.2 并存，ClientHello key_share 支持 X25519 + secp256r1(P-256)（修复只接受 P-256 的节点 RST），CertificateVerify 支持 RSA-PSS / ECDSA P-256/P-384，内置根 CA 证书链/有效期/CA 约束/SAN 主机名校验，失败阻断并显示证书错误；HTTP/2 客户端为真实实现（ALPN h2、连接前言/SETTINGS、HEADERS/CONTINUATION/DATA、HPACK 静态表 62 项 + 增量动态表 + Huffman 头值解码、窗口更新、PING/RST/GOAWAY），失败才新连接回退 HTTP/1.1；主文档缓冲 256 KB。实测单 QEMU 中 `browser https://cn.bing.com/` 经真实 HTTP/2 取回 226,177 B 首页并完整渲染（TLS1.3 证书链已校验横幅、蓝色链接、底部 `已加载 226177 字节 · 63 行`），点击正文链接→302→200 新页面经 HTTP/2 渲染、地址栏同步为目标 URL，后退/前进均再次经 HTTP/2 并恢复地址栏。CSS 新增：#id > .class/后代 > tag 三档优先级、hex/rgb/命名边框色、border-radius 不再误画边框、linear-gradient 取首色兜底、伪类按前缀近似；JS/DOM 新增：className/setAttribute('class') 回写 DOM、querySelector(.class/tag/tag.class)/querySelectorAll/getElementsByClassName（DOM 索引只含带 id 的元素）、innerText、getAttribute('class')；外链脚本/样式表、内联脚本、`<img>` BMP/PNG 解码、非 200 状态码横幅等 v4/v5 能力保留。边界：同步单线程加载（加载期间界面不响应点击），HTTP/2 无多流并发与服务器推送、主文档 256 KB 以上截断，无完整盒模型/浮动/flex/grid 与事件冒泡，内核内部跟随的 3xx 最终 URL 不回填地址栏（横幅注明已跟随），document.createElement 节点不入 DOM 树，同元素多次 JS style 回写只生效第一次；不支持 CRL/OCSP/证书透明、Ed25519。
- 观察项：全量回归中监视器应用曾出现 1 次用户态异常帧（RIP=0），重试与最终回归未复现，静态审查 syscall 48/monitor 无越界，风险评级中低（见 `worklines/monitorfix/REPORT.md`）。
- 商店应用需从应用商店服务器下载后才能运行；无 ext2 盘时装进内存盘，重启丢失。
- ISO：`wjzos-0.1.22.iso`，137,443,328 字节（约 131.1 MB），SHA-256 `85102bdb068ce3cb9eb192dd575d46cef9b460cdcbf17b595c23505d8d631283`，以发布包内 `SHA256SUMS.txt` 为准。

---

**重大更新（2026-08-25）**：WJZOS 已切换到自研微内核 `WJZKernel`，移除 Linux 内核依赖。通过 `linux-compat` 兼容层运行 Linux ELF 二进制。内核启动内存占用目标 < 128MB。

**当前状态（2026-11-30，v0.1.7）**：内核已能在 QEMU q35 与 UTM（iPad）里独立跑到终端，具备 USB 键盘/绝对指针（UHCI + EHCI）、ext2 读写、DHCP/TCP、内置浏览器（HTML/CSS 子集）、内核内建设置页与账户页、注册与更新清单服务器。v0.1.7 是一次全量代码审计后的修订版，修复 6 个缺陷，明细见 [docs/BUG-REPORT.md](docs/BUG-REPORT.md)。

---

## ✨ 特性

- **自研微内核** — WJZKernel: 进程管理、内存管理、VFS、IPC、设备驱动全部自主实现，启动内存 < 128MB
- **Linux 兼容** — linux-compat: ELF 加载器 + syscall 翻译层，让 Linux 二进制直接运行
- **内核内建界面** — 终端、设置页、账户页、浏览器全部跑在内核里，不依赖用户态 GUI
- **USB HID** — UHCI + EHCI 双控制器，键盘与绝对定位指针（usb-tablet）都能用
- **存储可写** — virtio-blk 块设备 + ext2 读写，设置、包、用户文件真正落盘
- **注册与更新清单** — 内核直接发 HTTP 上报设备、拉取最新版本
- **内置 MiniPy** — 内核里的 Python 子集解释器，能跑 initrd 里的脚本
- **全栈自研** — Init 系统、Wayland 合成器、桌面 Shell、包管理器全部自主实现
- **纯 C 开发** — 内核约 20,000 行 C（57 个文件），无脚本层，极致性能
- **双合成器** — 基于 wlroots 的合成器 + 完全自研的 Native Compositor（直接操作 DRM/GBM/EGL）
- **Dynamic Island 胶囊** — 灵感来自灵动岛，支持音乐、通知、充电、来电、AI 进度等 10+ 种状态
- **60fps 粒子启动动画** — 每应用独立主题色，散射/螺旋/波浪三种粒子样式
- **内置 AI 助手** — OpenAI 兼容 API，Function Calling 直接操控手机（执行命令、编辑文件、打开应用）
- **三源应用管理** — 统一管理原生、Android、Windows 应用
- **自研 WPK 包格式** — 支持压缩、加密、签名，4 种包类型，APK 直转 WPK
- **25 种语言运行时** — 内置 Python/Node/Go/Rust/Java/Lua/PHP/Ruby 等 25 种运行时，自动检测、自动安装、自动生成启动器
- **多平台构建** — Linux / Windows (WSL/Docker/Native) ISO 构建，多架构交叉编译
- **内置应用** — 通信、多媒体、网络、系统、工具五类，涵盖全部核心功能
- **系统服务层** — 统一管理蓝牙/Wi-Fi/蜂窝/电话/短信/相机/电源/权限/VPN/防火墙

---

## 📱 系统应用总览

| 类别 | 应用 | 说明 |
|------|------|------|
| **通信** | 📞 电话 | 拨号、接听、通话记录 |
| | 💬 短信 | 短信收发 |
| | 👤 联系人 | 通讯录管理 |
| **多媒体** | 📷 相机 | 拍照、录像、前后切换 |
| | 🖼️ 相册 | 图片/视频浏览与管理 |
| | 🎙️ 录音机 | 音频录制 |
| | 📸 截屏 | 截图、录屏 |
| | 🎵 时钟 | 时钟、闹钟、秒表 |
| **网络** | 📶 网络 | Wi-Fi 管理、连接、扫描 |
| | 🔵 蓝牙 | 设备扫描、配对、传输 |
| | 🌐 浏览器 | 网页浏览 |
| | 🔒 VPN | VPN 连接管理 |
| | 🛡️ 防火墙 | 网络安全、应用联网控制 |
| **系统** | ⚙️ 设置 | Wi-Fi/蓝牙/显示/声音/电池/字体/AI/日志/关于 |
| | 📁 文件 | 文件管理器 |
| | 📦 商店 | 应用商店 |
| | 🔄 更新 | OTA 系统更新 |
| | 🔐 权限 | 应用权限管理 |
| | 🔋 电源 | 电池监控、省电模式 |
| | ⌨️ 输入法 | 触屏键盘 |
| **工具** | 🧮 计算器 | 计算器 |
| | 📝 编辑器 | 代码编辑器 |
| | 📦 归档器 | 7-Zip 压缩/解压 |
| | 💾 备份 | 系统备份与恢复 |
| | 📋 剪贴板 | 剪贴板管理 |
| | ⏰ 闹钟 | 闹钟与定时器 |
| | 🌤️ 天气 | 天气预报 |
| | 📅 日历 | 日历与日程 |
| | 🖥️ 终端 | 终端模拟器 |
| | 🪟 拦截器 | 窗口拦截器 |

---

## 📐 架构

```
┌─────────────────────────────────────────────────────────────┐
│                       WJZOS 应用层                          │
│   Terminal  Settings  Files  Calc  Clock  Store  Editor    │
│   + Android APK (原生运行)  + Windows (Wine) 应用            │
├─────────────────────────────────────────────────────────────┤
│                    WJZOS Shell (GTK4/libadwaita)             │
│   Panel · Launcher · NavBar · QuickSettings · Capsule       │
│   LockScreen · NotificationCenter · AI Backend · Tray       │
├─────────────────────────────────────────────────────────────┤
│               WJZOS Compositor (Wayland)                     │
│   ┌──────────────┐  ┌──────────────────────────────────┐   │
│   │ wlroots 方案  │  │ Native Compositor (自研, 无依赖)  │   │
│   │ xdg-shell     │  │ DRM/KMS → GBM → EGL/GLES2       │   │
│   │ layer-shell   │  │ libinput → 手势引擎               │   │
│   │ 手势引擎      │  │ Wayland 最小协议集                 │   │
│   └──────────────┘  └──────────────────────────────────┘   │
├─────────────────────────────────────────────────────────────┤
│                    WJZOS Init (PID 1)                        │
│   4 阶段引导 · 服务管理 · 依赖解析 · 自动重启 · 属性系统    │
├─────────────────────────────────────────────────────────────┤
│               WJZKernel 微内核 (替代 Linux)                  │
│   进程管理 · 内存管理 · VFS · IPC · 设备驱动                │
│   ┌────────────────────────────────────────────────────┐   │
│   │ 内核内建界面 (不依赖用户态 GUI)                      │   │
│   │ 终端 shell · 设置页 · 账户页 · 浏览器 · MiniPy      │   │
│   └────────────────────────────────────────────────────┘   │
│   ┌────────────────────────────────────────────────────┐   │
│   │ linux-compat: ELF 加载器 + syscall 翻译层           │   │
│   │ 让 Linux ELF 二进制直接在 WJZKernel 上运行          │   │
│   └────────────────────────────────────────────────────┘   │
│   目标: 启动内存占用 < 128MB                                │
└─────────────────────────────────────────────────────────────┘
```

---

## 📁 项目结构

> 2027-01-02 整理的目录职责索引与当前发布/工作区说明见 [docs/PROJECT-STRUCTURE.md](docs/PROJECT-STRUCTURE.md)。下方保留原始全量目录说明。

```
wjzos/
├── WJZKernel/               # 自研微内核 (替代 Linux)
│   ├── boot.S               #   启动汇编 (Multiboot2, GDT, IDT, 页表)
│   ├── main.c               #   内核入口 (串口调试, VFS, 设备初始化)
│   ├── mm.c / heap.c        #   内存管理 (Buddy System 页分配器 + 内核堆)
│   ├── sched.c / task.c     #   调度器 + 进程管理 (ELF 加载, fork/exec/wait)
│   ├── usermode.c           #   环 3 切换 (syscall 门, 用户栈)
│   ├── vfs.c / initrd.c     #   虚拟文件系统 (ramfs/procfs/devfs) + cpio newc 解包
│   ├── ipc.c                #   IPC (消息队列/共享内存/管道)
│   ├── console.c / term.c   #   终端渲染 (字体, 滚动回看, ANSI 处理)
│   ├── shell.c              #   内置 shell (30+ 命令: ptr/settings/account/pkg/browser…)
│   ├── fb.c / font.c / cursor.c  # 帧缓冲, 点阵字体, 软件光标
│   ├── settings.c           #   内建设置页 (/etc/settings.conf 读写)
│   ├── account.c            #   账户页 (设备 ID, 注册上报, 更新清单)
│   ├── browser.c / http.c / html.c / tls.c  # 内置浏览器 (HTTP + HTML/CSS 子集)
│   ├── net.c / dhcp.c       #   ARP/IPv4/ICMP/UDP/TCP + DHCP 客户端
│   ├── virtio_blk.c / ext2.c #  virtio-blk 读写 + ext2 文件系统
│   ├── py.c                 #   MiniPy 解释器 (内核内脚本)
│   ├── ime.c / chewing_port.c # 输入法 (拼音/注音)
│   ├── cpu.c / pci.c / idt.c / timer.c / device.c / klib.c
│   ├── drivers/             #   设备驱动
│   │   ├── display.c        #     显示 (帧缓冲/GOP)
│   │   ├── input.c          #     输入 (PS/2, USB HID 键盘, USB 绝对/相对指针)
│   │   ├── usb.c            #     UHCI + EHCI 主机控制器, 枚举与传输
│   │   ├── storage.c        #     SDHCI (eMMC/SD) 寄存器级探测
│   │   ├── net.c            #     网卡 (virtio-net / Marvell)
│   │   ├── marvell.c / marvell_net.c
│   │   └── i2c.c            #     I2C 触摸
│   ├── chewing/             #   第三方注音输入法引擎 (未审计)
│   ├── WJZKernel.h          #   内核头文件 (全部接口定义)
│   ├── linker.ld            #   链接脚本
│   ├── Makefile             #   对象编译规则 (由 build-test/kernel.sh 驱动)
│   ├── build-initrd.sh      #   initrd 构建脚本
│   └── MEMORY_BUDGET.md     #   内存预算文档
│
├── build-test/              # 内核实机构建与测试 (Windows + MSYS2)
│   ├── kernel.sh            #   全量重编内核 (clang → x86_64-unknown-elf, zig lld 链接)
│   ├── mkinitrd.sh          #   编用户程序 + 打未压缩 cpio initrd
│   ├── mkiso.sh             #   以 wjzos-new.iso 为模板换内核/initrd/grub.cfg
│   ├── reg_server.py        #   注册与更新清单服务器 (8080, /api/latest, /wjzos.iso)
│   └── boottest.py 等        #   QEMU 冒烟测试与 QMP 注入脚本
│
├── docs/                    # 文档
│   ├── KERNEL-GUIDE.md      #   内核使用与排障
│   ├── SETTINGS.md          #   设置页说明
│   ├── BUG-REPORT.md        #   0.1.7 代码审计报告
│   └── LANGUAGE-RUNTIMES.md #   多语言运行时
│
├── linux-compat/            # Linux ABI 兼容层
│   ├── linux_compat.h       #   公共接口
│   ├── elf_loader.c         #   ELF64 加载器 (支持动态链接检测)
│   ├── syscall_table.c      #   ~150 个 Linux syscall 翻译
│   └── virtfs.c             #   虚拟文件系统 (/proc /sys /dev)
│
├── init/                    # PID 1 初始化系统
│   ├── main.c               #   入口：引导序列、信号处理
│   ├── service.c/.h         #   服务管理器（依赖、重启、阶段）
│   └── property.c/.h        #   系统属性（key-value）
│
├── compositor/              # 合成器方案 A：基于 wlroots
│   ├── main.c               #   入口
│   ├── server.c/.h          #   合成器初始化、协议注册
│   ├── output.c             #   DRM/KMS 显示输出
│   ├── input.c              #   键盘/触摸/指针输入
│   ├── toplevel.c           #   XDG 窗口管理
│   ├── layer_shell.c        #   状态栏/通知/覆盖层
│   └── gesture.c            #   触摸手势引擎
│
├── compositor-native/       # 合成器方案 B：完全自研（不依赖 wlroots）
│   ├── main.c               #   入口：初始化所有子系统
│   ├── compositor.h         #   核心数据结构
│   ├── drm.c                #   DRM/KMS 显示输出
│   ├── gbm.c                #   GBM 缓冲区管理
│   ├── renderer.c           #   EGL/GLES2 合成渲染
│   ├── input.c              #   libinput 事件处理 + xkb 键盘映射
│   ├── wm.c                 #   窗口管理器（命中测试/焦点/排列）
│   ├── animation.c          #   窗口动画
│   └── protocols/           #   Wayland 协议实现（按协议拆分）
│       ├── wl-compositor.c  #     wl_compositor / wl_surface / wl_region
│       ├── wl-shm.c         #     wl_shm / wl_shm_pool / wl_buffer
│       ├── wl-seat.c        #     wl_seat / wl_keyboard / wl_pointer / wl_touch
│       ├── xdg-shell.c      #     xdg_wm_base / xdg_surface / xdg_toplevel / xdg_popup
│       ├── subcompositor.c  #     wl_subcompositor / wl_subsurface
│       ├── dmabuf.c         #     zwp_linux_dmabuf_v1
│       └── layer-shell.c    #     wlr-layer-shell 协议
│
├── shell/                   # 桌面 Shell (GTK4 + libadwaita)
│   ├── main.c               #   入口：组件组装、手势绑定
│   ├── panel.c/.h           #   顶部状态栏（时间/电池/摄像头孔）
│   ├── launcher.c/.h        #   应用启动器（搜索/网格/上下文菜单）
│   ├── app-launcher.c/.h    #   60fps 粒子启动动画
│   ├── nav-bar.c/.h         #   底部导航栏（返回/主页/最近）
│   ├── quick-settings.c/.h  #   快速设置面板（Wi-Fi/蓝牙/亮度/音量）
│   ├── capsule.c/.h         #   Dynamic Island 胶囊通知系统
│   ├── notification.c/.h    #   顶部弹出通知
│   ├── notification-center.c/.h  # 通知中心
│   ├── lock-screen.c/.h     #   锁屏（密码验证）
│   ├── app-manager.c/.h     #   三源应用管理（原生/Android/Windows）
│   ├── ai-backend.c/.h      #   AI 助手后端（OpenAI API + Function Calling）
│   ├── mpris-monitor.c/.h   #   媒体播放监控（D-Bus/MPRIS）
│   ├── charging-monitor.c/.h #  充电状态监控
│   ├── recording-monitor.c/.h # 录屏监控
│   ├── screen-settings.c/.h #   屏幕设置
│   ├── search-overlay.c/.h  #   全局搜索
│   ├── dialog.c/.h          #   对话框系统
│   ├── tray.c/.h            #   系统托盘
│   └── system-services.c/.h #   系统服务核心层 (蓝牙/Wi-Fi/电话/短信/相机/电源/权限)
│
├── apps/                    # 内置应用
│   ├── terminal/            #   终端模拟器 (VTE)
│   ├── settings/            #   系统设置
│   ├── files/               #   文件管理器
│   ├── calc/                #   计算器
│   ├── clock/               #   时钟
│   ├── store/               #   应用商店
│   ├── code-editor/         #   代码编辑器
│   ├── time-machine/        #   备份工具
│   ├── winblocker/          #   窗口拦截器
│   ├── file-archiver/       #   7-Zip 文件归档器 (压缩/解压)
│   ├── bluetooth/           #   蓝牙设备管理
│   ├── network/             #   Wi-Fi 与网络管理
│   ├── phone/               #   拨号与通话
│   ├── messages/            #   短信收发
│   ├── contacts/            #   通讯录
│   ├── camera/              #   相机 (拍照/录像)
│   ├── gallery/             #   相册 (图片/视频)
│   ├── browser/             #   网页浏览器
│   ├── recorder/            #   录音机
│   ├── screenshot/          #   截屏与录屏
│   ├── clipboard/           #   剪贴板管理
│   ├── alarm/               #   闹钟与定时器
│   ├── weather/             #   天气预报
│   ├── calendar/            #   日历与日程
│   ├── vpn/                 #   VPN 连接管理
│   ├── firewall/            #   防火墙
│   ├── updater/             #   系统更新 (OTA)
│   ├── power/               #   电源与电池管理
│   ├── permissions/         #   应用权限管理
│   └── input-method/        #   触屏键盘与输入法
│
├── desktop/                 # 桌面端程序 (Rust)
│   └── crates/wjz-settings/ #   ClassIsland 风格设置界面 (Iced)
│
├── wpk/                     # WPK 包管理器 CLI
│   └── main.c               #   wpk install/remove/list/info/verify
│
├── libwjz/                  # WPK 核心库
│   ├── wpk-format.c/.h      #   包格式定义（64 字节头）
│   ├── wpk-compress.c/.h    #   压缩（zstd/zlib）
│   ├── wpk-crypto.c/.h      #   加密 + 签名
│   ├── wpk-package-db.c/.h  #   已安装包数据库
│   └── wpk-runtime.c/.h     #   多语言运行时管理（25 种语言）
│
├── config/                  # 配置文件
│   ├── compositor.json      #   合成器配置（手势/触控/装饰）
│   ├── ai.json              #   AI 助手配置（endpoint/model/key）
│   ├── floating-windows.json #  浮动窗口规则
│   └── sway/                #   Sway 配置（兼容层）
│
├── cross/                   # 交叉编译
│   ├── aarch64.ini          #   Meson 交叉编译配置
│   └── build-aarch64.sh     #   交叉编译脚本
│
├── iso/                     # ISO 构建
│   ├── build-iso.sh         #   Linux 构建脚本
│   ├── build-iso-windows.bat #  Windows 一键构建
│   └── build-iso-windows.ps1 #  Windows PowerShell 构建
│
├── android/                 # Android 子系统
│   └── setup-waydroid.sh    #   Waydroid 安装配置
│
├── windows/                 # Windows 子系统
│   └── setup-wine.sh        #   Wine 安装配置
│
├── vm/                      # 虚拟机
│   ├── create-disk.sh       #   创建虚拟磁盘
│   └── run.sh               #   QEMU 启动脚本
│
├── base/                    # 基础系统
│   ├── packages.txt         #   依赖包列表
│   ├── setup-base.sh        #   基础环境配置
│   ├── configure-system.sh  #   系统配置
│   └── hw-detect.sh         #   硬件检测
│
├── examples/                # 示例包
│   ├── python-hello/        #   Python 示例 (manifest.toml + main.py)
│   ├── node-hello/          #   Node.js 示例 (manifest.toml + main.js)
│   └── go-hello/            #   Go 示例 (manifest.toml + main.go)
│
├── tools/                   # 工具脚本
│   └── wjz-log-decrypt.py   #   加密日志解密查看工具
│
├── apk2wpk.py               # APK → WPK 转换工具（纯 Python，不依赖 aapt）
├── mkwpk.py                 # WPK 交互式打包工具（含 APK 转换选项）
├── build-phone.sh           # 手机镜像构建 (支持多设备)
├── meson.build              # 顶层构建配置
└── meson_options.txt        # 构建选项
```

---

## 🚀 快速开始

### 使用 WJZKernel 微内核

实际构建走 `build-test/` 里的脚本（Windows + MSYS2，clang 交叉编到 `x86_64-unknown-elf`，用 zig 自带的 lld 链接）：

```bash
# 全量重编内核（产物 WJZKernel/WJZKernel.elf）
bash build-test/kernel.sh

# 打 initrd（未压缩 cpio newc；顺带编 hello/badptr/sysinfo/vm 和 etc/settings.conf）
bash build-test/mkinitrd.sh

# 拿 wjzos-new.iso 当模板，换内核 + initrd + grub.cfg 出可启动 ISO
bash build-test/mkiso.sh          # → build-test/wjzos-initrd.iso

# 本机跑（q35 必须带 usb=on，否则没有 USB 总线）
qemu-system-x86_64 -M q35,usb=on \
  -device usb-kbd -device usb-tablet \
  -cdrom build-test/wjzos-initrd.iso -m 256 -serial stdio
```

命令行里可用的检查项：`version`、`info`、`mem`、`lspci`、`blk`、`mount`、`net`、`ptr`、
`settings`、`account`、`register`、`update`、`pkg`、`browser`、`python`、`run`。

### 使用传统 Linux 内核

```bash
# 基于 wlroots 的合成器
meson setup build --prefix=/usr
meson compile -C build
sudo meson install -C build

# 运行
WAYLAND_DISPLAY=wayland-0 wjzos-shell
```

### 前置依赖

```bash
# Arch Linux
sudo pacman -S meson ninja gcc pkg-config \
    gtk4 libadwaita json-glib vte3 \
    wayland wayland-protocols libdrm mesa gbm egl \
    libinput libxkbcommon fontconfig freetype2 libpng cairo zstd

# Ubuntu/Debian
sudo apt install meson ninja-build gcc pkg-config \
    libgtk-4-dev libadwaita-1-dev libjson-glib-dev libvte-2.91-dev \
    libwayland-dev libdrm-dev libegl-dev libgles-dev libgbm-dev \
    libinput-dev libxkbcommon-dev libfontconfig-dev libfreetype-dev \
    libpng-dev libcairo2-dev libzstd-dev
```

### 构建

```bash
# 默认构建（基于 wlroots 的合成器）
meson setup build --prefix=/usr
meson compile -C build

# 使用自研 Native Compositor
meson setup build --prefix=/usr -Dnative_compositor=true
meson compile -C build

# 安装
sudo meson install -C build
```

### 运行

```bash
# 在现有 Wayland 合成器中嵌套运行
WAYLAND_DISPLAY=wayland-0 wjzos-shell

# 直接运行合成器（需要 DRM 权限）
sudo ./build/wjzos-compositor
```

---

## 📱 手机镜像构建

```bash
# 本地编译 (x86_64)
./build-phone.sh local

# 交叉编译 (ARM64)
./build-phone.sh local --device generic-arm64

# PinePhone
./build-phone.sh local --device pinephone

# pmbootstrap 完整镜像
./build-phone.sh pmbootstrap --device pinephone
```

详见 [cross/BUILD-PHONE.md](cross/BUILD-PHONE.md)。

---

## 💿 ISO 构建

### 前置依赖 (Arch Linux)

```bash
sudo pacman -S archiso git meson ninja gcc pkg-config
```

### 构建可启动 ISO

```bash
# 基于 wlroots 合成器（默认）
sudo ./iso/build-iso.sh

# 使用自研 Native Compositor
sudo ./iso/build-iso.sh --native

# 自定义输出路径
sudo ./iso/build-iso.sh --output /tmp/wjzos.iso

# 输出: build/wjzos-YYYYMMDD.iso
```

### 烧录到 U 盘

```bash
# Linux (dd)
sudo dd if=build/wjzos-YYYYMMDD.iso of=/dev/sdX bs=4M status=progress

# Windows — 使用 Rufus (https://rufus.ie)
```

### QEMU 测试（无需 U 盘）

```bash
# 安装 QEMU
sudo pacman -S qemu-full  # Arch
sudo apt install qemu-system-x86  # Ubuntu

# 启动（需要 KVM 加速）
qemu-system-x86_64 -m 2048 -cdrom build/wjzos-YYYYMMDD.iso -enable-kvm -vga virtio

# 无 KVM（软件模拟，较慢）
qemu-system-x86_64 -m 2048 -cdrom build/wjzos-YYYYMMDD.iso -vga virtio
```

### Live 环境

ISO 启动后自动进入 Sway 桌面 + WJZOS Shell。

| 命令 | 功能 |
|------|------|
| `wjzos-welcome` | 显示欢迎信息和快捷键 |
| `wjzos-hw-detect` | 硬件检测 |
| `wjzos-hw-apply` | 自动安装 GPU 驱动 |
| `wjzos-install` | 安装到硬盘（archinstall） |
| `Super+Return` | 打开终端 |
| `Super+Q` | 关闭窗口 |
| `Super+Shift+E` | 退出桌面 |

Live 用户: `wjz/wjz` (sudo 免密)，root: `root/wjzos`

### Windows 构建

```powershell
# WSL 模式（推荐）
.\iso\build-iso-windows.ps1 -Mode WSL

# Docker 模式
.\iso\build-iso-windows.ps1 -Mode Docker

# 或直接双击
iso\build-iso-windows.bat
```

详见 [BUILD_WINDOWS.md](BUILD_WINDOWS.md)。

---

## 🎨 Shell 组件详解

### 胶囊通知 (Dynamic Island)

灵感来自 iPhone Dynamic Island，支持双侧胶囊 + 摄像头孔居中：

| 左侧模式 | 触发条件 | 显示内容 |
|----------|---------|---------|
| 🎵 音乐 | MPRIS 播放中 | 歌名/艺术家、进度条、播放控制 |
| 📩 通知 | 应用推送 | 应用名、标题、正文（队列，4s 自动消失）|
| 🔋 充电 | 插入电源 | 电量百分比、充电状态 |
| 📞 来电 | 电话呼入 | 来电者、来电中/通话中 |
| 🤖 AI | AI 执行操作 | 操作名称、执行进度 |

| 右侧模式 | 显示内容 |
|----------|---------|
| ⏱ 计时器 | 倒计时 |
| 📹 录屏 | 录屏时长 |
| 📡 热点 | 连接设备数 |
| 🏃 运动 | 步数/距离/卡路里 |

### 应用启动动画

60fps 粒子特效，5 个阶段，600ms 完成：

```
  0ms   图标按下发光扩散
  50ms  图标放大 (ease_out_back)
 150ms  60 个粒子爆开（散射/螺旋/波浪）
 350ms  UI 元素飞入（标题栏→内容区→底栏）
 500ms  内容淡入
 600ms  完成，可交互
```

每个应用有独立主题色和粒子样式：

| 应用 | 主题色 | 粒子样式 |
|------|--------|---------|
| Settings | `#7EB8FF` 蓝 | 散射 |
| Terminal | `#00FF80` 绿 | 螺旋 |
| Files | `#FFCC4D` 黄 | 散射 |
| Clock | `#FF6680` 粉 | 波浪 |
| Calc | `#E080FF` 紫 | 散射 |
| Code Editor | `#4DCCE6` 青 | 螺旋 |
| Store | `#FF9933` 橙 | 散射 |

### AI 助手

支持 OpenAI 兼容 API，通过 Function Calling 直接操控手机：

```json
// /opt/wjzos/config/ai.json
{
    "endpoint": "https://api.openai.com/v1/chat/completions",
    "api_key": "sk-...",
    "model": "gpt-4o",
    "system_prompt": "你是 WJZOS 手机上的 AI 助手..."
}
```

可用操作：
- `run_command` — 执行 shell 命令
- `read_file` — 读取文件内容
- `edit_file` — 编辑文件（查找替换）
- `open_app` — 打开应用
- `list_files` — 列出目录文件

---

## 📦 WPK 包格式

自研二进制包格式，64 字节文件头：

```
┌──────────────────────────────────────────┐
│ Magic: "WPK\x00"                        │
│ Version: 1                               │
│ Flags: compress(zstd/lz4) | encrypt | sign │
│ Manifest offset + length                 │
│ Payload offset + length                  │
│ Signature offset + length                │
│ Header CRC32                             │
├──────────────────────────────────────────┤
│ Manifest (TOML)                          │
├──────────────────────────────────────────┤
│ Payload (压缩/加密)                      │
├──────────────────────────────────────────┤
│ Signature (可选)                         │
└──────────────────────────────────────────┘
```

### 包类型

| 类型 | 说明 | 运行方式 |
|------|------|---------|
| `native` | 原生 Linux 应用 | 直接执行 |
| `android` | Android APK | 系统自动选择运行时（不绑定特定虚拟机） |
| `windows` | Windows 应用 | Wine |
| `hybrid` | 混合包 | 多运行时组合 |

### APK → WPK 转换

将 Android APK 直接转换为 WPK 包，无需 aapt/aapt2，纯 Python 实现：

```bash
# 命令行方式
python3 apk2wpk.py app.apk                       # 基本转换
python3 apk2wpk.py app.apk -o myapp.wpk           # 指定输出
python3 apk2wpk.py app.apk --author dev --name myapp  # 完整参数
python3 apk2wpk.py app.apk --compress zstd         # zstd 高压缩

# 交互式方式（通过 mkwpk.py 菜单选项 6）
python3 mkwpk.py
# → 选择 6. .wpk — Android APK 转换为 WPK
# → 输入 APK 路径 → 输入开发者 → 自动完成
```

**功能特性：**
- 纯 Python 解析 APK 二进制 AndroidManifest.xml（不依赖 aapt/aapt2）
- 自动提取包名、版本号、应用名、最低 SDK
- 文本 XML 回退支持（测试/非标准 APK）
- 生成符合 WPK v1 格式的包，`type = "android"`
- Payload 包含原始 APK + 系统启动脚本

**WPK 包结构（Android 类型）：**
```
[WPK Header 64B]  magic="WPK\x00" v1
[Manifest]        ZLIB/ZSTD 压缩
                    → type = "android"
                    → apk_path = "app.apk"
                    → package_id = "com.example.app"
[Payload]         ZLIB/ZSTD 压缩
                    ├── app.apk          ← 原始 APK
                    └── bin/run-apk.sh   ← 运行时无关的启动脚本
```

### 通用打包

```bash
# 打包原生应用
python3 mkwpk.py
# → 选择包类型（C/Java/JS/Python/编译产物）
# → 选择源码目录 → 输入包名和开发者

# 安装
wpk install app.wpk

# 列出已安装
wpk list

# 查看包信息
wpk info app.wpk

# 验证签名
wpk verify app.wpk
```

---

## 🌐 多语言运行时

WPK 内置 25 种语言运行时支持。语言包安装时，系统自动检测运行时、自动安装缺失依赖、自动生成启动脚本。

### 支持的语言

| 语言 | 类型 | 入口文件 | 包管理器 |
|------|------|---------|----------|
| 🐍 Python | 解释型 | `main.py` | pip3 |
| 📦 Node.js | 解释型 | `main.js` | npm |
| 💎 Ruby | 解释型 | `main.rb` | gem |
| 🐹 Go | 编译型 | `main.go` | go |
| 🦀 Rust | 编译型 | `main.rs` | cargo |
| ☕ Java | 编译型 | `Main.java` | mvn |
| 🌙 Lua | 解释型 | `main.lua` | luarocks |
| 🐘 PHP | 解释型 | `main.php` | composer |
| 🐪 Perl | 解释型 | `main.pl` | cpanm |
| 🟣 .NET (C#) | 编译型 | `Program.cs` | dotnet |
| 🟪 Haskell | 编译型 | `Main.hs` | cabal |
| 💜 Elixir | 解释型 | `main.exs` | mix |
| 🐦 Swift | 编译型 | `main.swift` | swift |
| 🐚 Bash | 解释型 | `main.sh` | — |
| 📊 R | 解释型 | `main.r` | R |
| 🔬 Julia | 解释型 | `main.jl` | julia |
| 🔴 Scala | 编译型 (JVM) | `Main.scala` | sbt |
| 🟡 Kotlin | 编译型 (JVM) | `Main.kt` | gradle |
| 🎯 Dart | 编译型 | `main.dart` | dart |
| ⚡ Zig | 编译型 | `main.zig` | — |
| 🟢 Nim | 编译型 | `main.nim` | nimble |
| 💎 Crystal | 编译型 | `main.cr` | shards |
| 🔷 V | 编译型 | `main.v` | — |
| 🏗️ Odin | 编译型 | `main.odin` | — |
| 🔥 Mojo | 编译型 | `main.mojo` | magic |

### 运行时管理

```bash
# 查看所有运行时状态
wpk runtime list

# 详细模式（显示路径、版本、包管理器）
wpk runtime list -v

# 检测特定语言
wpk runtime detect python
wpk runtime detect rust

# 安装运行时
wpk runtime install python
wpk runtime install go
wpk runtime install rust
```

### 打包语言应用

```bash
# 交互式打包（选择语言编号 7-31）
python3 mkwpk.py

# 或手动创建 manifest.toml
```

manifest.toml 示例（Python）:

```toml
[package]
name = "my-python-app"
version = "1.0.0"
release = 1
description = "我的 Python 应用"
author = "dev"
license = "MIT"
arch = "any"
type = "native"

[runtime]
language = "python"
exec = "main.py"
# interpreter = "python3"      # 可选：覆盖默认解释器
# args = "-u"                   # 可选：额外启动参数
# min_version = "3.8"           # 可选：最低版本要求
```

详见 [docs/LANGUAGE-RUNTIMES.md](docs/LANGUAGE-RUNTIMES.md)。

---

## 🔧 系统服务 API

`shell/system-services.h` 提供统一的系统服务接口：

| 服务 | API | 说明 |
|------|-----|------|
| 蓝牙 | `svc_bt_*` | 开关、扫描、配对、连接、文件传输 |
| Wi-Fi | `svc_wifi_*` | 开关、扫描、连接、断开、信号 |
| 蜂窝 | `svc_cellular_*` | SIM 卡、移动数据、信号 |
| 电话 | `svc_phone_*` | 拨号、接听、挂断、静音 |
| 短信 | `svc_sms_*` | 发送、接收、未读计数 |
| 相机 | `svc_camera_*` | 拍照、录像、前后切换 |
| 电源 | `svc_power_*` | 电池、亮度、休眠、重启、关机 |
| 权限 | `svc_perm_*` | 检查、授予、撤销权限 |
| 截屏 | `svc_screenshot_*` | 全屏、区域截图 |
| 录屏 | `svc_screenrecord_*` | 开始、停止录屏 |
| 剪贴板 | `svc_clipboard_*` | 文本/图片复制、历史 |
| VPN | `svc_vpn_*` | 连接、断开 |
| 防火墙 | `svc_firewall_*` | 启用、规则、应用封锁 |
| 定位 | `svc_location_*` | GPS 定位 |
| 更新 | `svc_updater_*` | 检查、下载、安装更新 |

---

## ⚙️ 配置

### 合成器 (`/etc/wjzos/compositor.json`)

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
        "long_press_ms": 500,
        "double_tap_ms": 300
    },
    "decoration": {
        "border_width": 2,
        "gaps_inner": 4,
        "focused_color": "#7eb8ff",
        "unfocused_color": "#1a1a24"
    }
}
```

### 手势映射

| 手势 | 动作 |
|------|------|
| 左边缘 → 右滑 | 返回 (Escape) |
| 右边缘 → 左滑 | 返回 (Escape) |
| 底部 → 上滑 | 主页 (Super) |
| 顶部 → 下滑 | 快速设置 / 通知 |
| 长按 | 上下文菜单 |
| 双击 | 唤醒 / 切换 |

---

## 🧱 自研合成器 vs wlroots

| 特性 | wlroots 方案 | 自研方案 |
|------|-------------|---------|
| 外部依赖 | wlroots ~10 万行 | 无 |
| 自有代码 | ~2,000 行 | ~1,800 行（全部） |
| 硬件控制 | 通过 wlroots API | 直接操作 DRM/GBM/EGL |
| 渲染方式 | 场景图自动合成 | GLES2 手动合成 |
| 输入处理 | 自动分发 | libinput 直接处理 |
| 适用场景 | 快速开发、功能完整 | 深度定制、极简部署 |

---

## 🧱 WJZKernel 微内核

> 网络（DHCP/驱动）、内存上限、UEFI 打包、内置 Python 的具体用法与排障，
> 见 [docs/KERNEL-GUIDE.md](docs/KERNEL-GUIDE.md)。
>
> Rust + Iced 写的设置应用（仿 ClassIsland 版式），见 [docs/SETTINGS.md](docs/SETTINGS.md)。

### 内存预算 (< 128MB)

| 类别 | 大小 | 说明 |
|------|------|------|
| 内核静态 | ~1MB | 代码+数据+BSS+页表 |
| 内核堆 | ~4MB | Buddy 分配器+进程表+VFS+IPC |
| 用户空间 | ~84MB | init+Shell+合成器+应用+共享库 |
| **总计** | **~89MB** | 余量 ~39MB |

### 核心组件

| 组件 | 文件 | 功能 |
|------|------|------|
| 启动 | `boot.S` | Multiboot2, GDT, IDT, 4 级页表, 长模式 |
| 内存 | `mm.c` / `heap.c` | Buddy System 页分配器, 内核堆 |
| 调度 | `sched.c` | 32 级优先队列, 时间片轮转, 抢占式 |
| 进程 | `task.c` / `usermode.c` | ELF 加载, fork/exec/wait/kill/signal, 环 3 切换 |
| VFS | `vfs.c` / `initrd.c` | ramfs/procfs/devfs, cpio newc 解包 |
| IPC | `ipc.c` | 消息队列, 共享内存, 管道 |
| 显示 | `drivers/display.c` / `fb.c` / `cursor.c` | 帧缓冲, 双缓冲翻转, 软件光标 |
| 输入 | `drivers/input.c` | PS/2 键盘, USB HID 键盘, USB 绝对/相对指针 |
| USB | `drivers/usb.c` | UHCI + EHCI 主机控制器, 端口枚举, 控制/中断/批量传输 |
| 存储 | `virtio_blk.c` / `ext2.c` / `drivers/storage.c` | virtio-blk 读写, ext2 目录/文件读写, SDHCI(eMMC/SD) 寄存器级探测 |
| 网络 | `net.c` / `dhcp.c` / `drivers/net.c` | virtio-net / Marvell 网卡, ARP/IPv4/ICMP/UDP/TCP, DHCP 客户端 |
| 应用层 | `browser.c` / `http.c` / `html.c` / `tls.c` | 内置浏览器, HTTP 客户端, HTML/CSS 子集排版 |
| 设置 | `settings.c` | 内核内建设置页, `/etc/settings.conf` 读写 |
| 账户 | `account.c` | 设备 ID, 注册上报, 更新清单查询 |
| 终端 | `console.c` / `term.c` / `shell.c` | 终端渲染, 滚动回看, 30+ 内置命令 |
| 脚本 | `py.c` | MiniPy 解释器 |

### Linux 兼容层

| 组件 | 文件 | 功能 |
|------|------|------|
| ELF 加载 | `elf_loader.c` | ELF64 加载, PT_INTERP 检测, auxval 设置 |
| syscall | `syscall_table.c` | ~150 个 Linux syscall → WJZOS 翻译 |
| 虚拟 FS | `virtfs.c` | /proc/meminfo, /proc/cpuinfo, /dev/null 等 |

## 🗺️ 路线图

### 已完成 ✅

- [x] **WJZKernel 微内核**（替代 Linux，启动内存 < 128MB）
- [x] **linux-compat 兼容层**（ELF 加载器 + ~150 个 syscall 翻译）
- [x] Init 系统（4 阶段引导、服务管理）
- [x] 基于 wlroots 的合成器
- [x] 自研 Native Compositor（DRM/GBM/EGL/libinput）
- [x] 完整 Shell（面板、启动器、导航栏、胶囊、通知、锁屏）
- [x] 60fps 粒子启动动画
- [x] AI 助手（OpenAI Function Calling）
- [x] 三源应用管理（原生/Android/Windows）
- [x] WPK 包管理器（install/remove/list/info/verify）
- [x] APK → WPK 转换工具（纯 Python，不依赖 aapt）
- [x] WPK Android 运行时解耦（不绑定 waydroid/adb，系统统一调度）
- [x] **25 种语言运行时**（Python/Node/Go/Rust/Java/Lua/PHP/Ruby/Haskell/Elixir/Swift/Dart/Zig/Nim/Crystal/V/Odin/Mojo/Scala/Kotlin/.NET/R/Julia/Perl/Bash）— 自动检测、自动安装、自动生成启动器
- [x] 快速设置（Wi-Fi/蓝牙/亮度/音量/录屏）
- [x] MPRIS 媒体控制
- [x] 充电监控
- [x] 搜索覆盖
- [x] 内置应用（终端/设置/文件/浏览器/商店/编辑器等）
- [x] 多架构交叉编译 (aarch64, x86_64)
- [x] ISO 构建（Linux/Windows）
- [x] **SHM buffer 完整生命周期**（pool resize, format negotiation, 13 种格式）— `protocols/wl-shm.c`
- [x] **DMA-BUF 零拷贝支持**（zwp_linux_dmabuf_v1, EGLImage 多平面, modifier）— `protocols/dmabuf.c`
- [x] **wl_keyboard 完整实现**（xkbcommon keymap 发送, modifier 同步, key 事件, repeat info）— `protocols/wl-seat.c`
- [x] **wl_pointer 完整实现**（光标设置, 按钮事件, 滚轮/触摸板轴, 轴停止）— `protocols/wl-seat.c`
- [x] **wl_touch 完整实现**（down/up/motion, 10 点触摸, frame 批处理, cancel 中断）— `protocols/wl-seat.c`
- [x] **xdg_toplevel 完整状态**（maximize, fullscreen, minimize, bounds, wm_capabilities, configure）— `protocols/xdg-shell.c`
- [x] **xdg_popup 完整实现**（grab, reposition, positioner 全部属性）— `protocols/xdg-shell.c`
- [x] **wl_subcompositor 完整实现**（subsurface, sync/desync, place above/below）— `protocols/subcompositor.c`
- [x] **Layer shell 协议**（状态栏、通知、覆盖层, 4 层级）— `protocols/layer-shell.c`
- [x] **wl_compositor / wl_surface / wl_region**（attach, damage, commit, frame, scale, transform）— `protocols/wl-compositor.c`
- [x] **libinput → Wayland 事件桥接**（键盘/指针/触摸全事件链）— `input.c`
- [x] **窗口管理器**（surface 命中测试, toplevel 焦点管理, 激活状态切换）— `wm.c`
- [x] **EGL/GLES2 合成渲染器**（着色器编译, 纹理管理, 正交投影, SHM 纹理上传）— `renderer.c`
- [x] **内核 USB HID**（UHCI + EHCI，q35 下 8086:293a，键盘 + usb-tablet 绝对坐标）— `drivers/usb.c`、`drivers/input.c`
- [x] **内核 ext2 读写 + virtio-blk 写入**（设置与包真正落盘，重启保留）— `ext2.c`、`virtio_blk.c`
- [x] **内核内建浏览器**（HTTP/1.1、分块解码、HTML/CSS 子集、中文排版）— `browser.c`、`http.c`、`html.c`
- [x] **内核内建设置页 / 账户页**（关于、显示、外观、输入、账户；改完立即生效并落盘）— `settings.c`、`account.c`
- [x] **注册与更新清单**（设备 ID 上报、`/api/latest` 版本查询、固定下载地址 `/wjzos.iso`）— `account.c`、`build-test/reg_server.py`
- [x] **指针对齐**（触控/鼠标上下方向修正，`ptr x|y|abs` 运行时翻转）— `drivers/input.c`、`shell.c`
- [x] **Rust 桌面 0.1.20 台前调度**（最多 6 应用、前台唯一/后台挂起、缩略卡片切换与上滑关闭）— `WJZKernel/ruststore/src/desktop.rs`
- [x] **0.1.20 原生应用与启动动画**（文件/备忘录/计算器、6 应用 Dock、启动与回桌面缩放动画、重启/关机菜单）— `desktop.rs`、`fb.c`、`store.c`
- [x] **v0.1.7 全量代码审计**（42 个 .c 告警扫描 + 关键路径通读，修 6 处缺陷）— [docs/BUG-REPORT.md](docs/BUG-REPORT.md)

### 进行中 🔧

- [x] **窗口动画系统**（打开/关闭/焦点切换, 4 种缓动函数, 60fps 插值）— `animation.c`
- [x] **交互式窗口移动**（鼠标拖拽, 实时跟踪, grab 机制）— `protocols/xdg-shell.c`
- [x] **交互式窗口调整大小**（边缘拖拽, 最小/最大尺寸约束, resize configure）— `protocols/xdg-shell.c`
- [x] **窗口最小化**（隐藏窗口, 焦点自动切换, deactivated 状态）— `protocols/xdg-shell.c`
- [x] **Popup grab**（指针事件转发, 点击外部自动关闭）— `protocols/xdg-popup.c`
- [x] **Popup reposition**（动态重定位, repositioned 事件）— `protocols/xdg-popup.c`
- [x] **父子窗口关系**（set_parent, 约束子窗口位置）— `protocols/xdg-popup.c`
- [x] **Layer shell popup 关联**（popup 绑定到 layer surface）— `protocols/layer-shell.c`
- [x] **Layer shell configure 事件**（完整位置/尺寸计算, 4 锚定 + exclusive zone）— `protocols/layer-shell.c`
- [x] **JSON 配置解析**（compositor.json 完整解析, 无外部依赖）— `main.c`
- [x] **窗口排列管理**（maximize/fullscreen 自动布局）— `wm.c`
- [ ] 手势引擎（边缘滑动、捏合、惯性滚动）— `input.c` 基础框架已有，需实现手势识别状态机
- [ ] DPMS 自动关闭/唤醒 — 需监听 idle 定时器，调用 drmModeSetCrtc / DPMS

### 计划 📋

- [ ] 屏幕旋转（加速度计）— 需 iio-sensor-proxy 集成，wl_output transform 通知
- [ ] DRM overlay plane（硬件合成，零 GPU 开销）— 需 DRM plane 分配和属性设置
- [ ] 蜂窝网络（ModemManager + eg25-manager）— 调制解调器支持
- [ ] 摄像头支持（libmegapixels / V4L2）— 摄像头 pipeline
- [ ] HDR / 广色域 — 需 EGL 扩展和 DRM color management
- [ ] VRR（可变刷新率）— 需 DRM VRR 属性和自适应 page flip
- [ ] ART 移植（原生 Android Runtime，彻底去除容器依赖）
- [ ] 光标主题（XCURSOR 加载, HiDPI 缩放）
- [ ] 触摸反馈（振动, 水波纹视觉反馈）
- [ ] 多输出支持（外接显示器, 镜像/扩展模式）
- [ ] DRM lease（VR 头显直通）

---

## 🛠️ 技术栈

| 类别 | 技术 |
|------|------|
| 语言 | C (C17), Python 3 |
| 内核 | **WJZKernel** (自研微内核，替代 Linux) |
| 兼容层 | **linux-compat** (ELF 加载 + syscall 翻译) |
| GUI | GTK4 + libadwaita + VTE 3.91 |
| 构建 | Meson + Ninja（用户态） / `build-test/*.sh` + clang `x86_64-unknown-elf` + zig lld（内核） |
| 运行 | QEMU q35（本地测试） / UTM（iPad，aarch64 宿主跑 x86_64 半虚拟化） |
| 合成器 | wlroots 0.18 / 自研 DRM/GBM/EGL |
| 输入 | libinput + xkbcommon |
| 音频 | PipeWire + WirePlumber |
| 网络 | NetworkManager + iwd + dhcpcd |
| 蓝牙 | BlueZ |
| 输入法 | Fcitx5 |
| Android | APK 直转 WPK，运行时由系统调度 |
| Windows | Wine + Winetricks |
| 包格式 | WPK (自研) |
| 目标硬件 | 通用 (x86_64 / ARM64 / PinePhone 等) |
| 目标架构 | x86_64, aarch64 |

---

## 🔄 更新日志

### 2026-11-30 — v0.1.7 内核代码审计

对 `WJZKernel/` 全部自有源码（57 个 .c，约 20,157 行，不含 `chewing/`）做了一次全量审计：`-Wall -Wextra` 逐文件编译扫描 42 个编译单元，再通读 USB/EHCI、输入、ext2、VFS、net/http、settings、cursor 等关键路径，并做了无边界 `strcpy/sprintf`、`sizeof` 误用、`for(...<=...)`、无超时循环、有符号/无符号混比等定向排查。完整方法与未修项见 [docs/BUG-REPORT.md](docs/BUG-REPORT.md)。

#### 🔴 严重（功能静默失效）

| 修复 | 文件 | 描述 |
|------|------|------|
| 设置项被丢弃 | `settings.c` | `N_ITEMS` 定义为 17，而 `g_items[]` 实际 19 条，循环把最后两项 `register` / `update` 跳过 —— 设置→账户页因此少了「注册账号」「检查更新」两个执行按钮。改为 19 |
| 鼠标上下反向 | `drivers/input.c` | USB 相对鼠标的 `dy` 与内核内部约定（向上为正）符号相反，`usb_mouse_report` 与 `usb_abs_report` 的 `touch_abs=0` 分支都直接透传 HID 的“向下为正”。两处改为 `-dy` |

#### 🟠 中（越界 / 数据损坏）

| 修复 | 文件 | 描述 |
|------|------|------|
| HTTP 分块解码越界 | `http.c` | `chunked_decode` 中 `size = len - in` 在 `in > len` 时为 -1，转 `size_t` 后 `memmove` 长度变成 `SIZE_MAX`。改为先判越界再夹紧 |
| ext2 目录项越界读 | `ext2.c` | `nlen < 256` 对 `uint8_t` 恒真，等于没校验。改为 `off + 8u + nlen <= bs` |
| TCP 静默丢包 | `net.c` | 接收缓冲满时仍按整段推进 `rcv_nxt` 并回 ACK，等于替对端确认了被丢弃的数据（`TCP_RBUF` 256KB < `RAW_MAX` 512KB，大页面会截断）。改为只推进实际收下的长度 |

#### 🟡 轻（编译/可维护性）

| 修复 | 文件 | 描述 |
|------|------|------|
| 隐式声明 | `pci.c` | 用了 `memset` 未 include `string.h` |
| 硬编码下标 | `settings.c` | 主题“立即生效”写成 `if (i == 8)`，改为按 key 比较 |

#### 遗留待修（已记录）

- `vfs.c` ramfs 单文件 16MB 上限（`order < 12`），超限写入会越界
- `push_event` 与中断上下文存在竞争
- 设置页 `SAVE_MAX` 只覆盖 1024×768，1280×720 下底部残留
- EHCI `len = maxp - remain` 未校验 `remain <= maxp`，疑与偶发卡住相关
- UTF-8 四字节字符退格处理不完整
- `py.c` / `tls.c`（证书校验策略）/ `chewing` 未深审

### 2026-11-25 — v0.1.6 触控与输入

- EHCI 键盘与 usb-tablet 绝对指针在 q35 / UTM 下可用，输入不再卡死
- 触控上下方向修正：默认不翻转，`ptr y` / `ptr x` 可运行时切换并落盘
- 设置页新增 `settings_live()`（改完立即生效）与 `settings_set()`，`settings_boot` 退役

### 2026-06-15 — 合并修复

将两份压缩包（`wjzos_9th.zip` + `wjzos_9th2.zip`）合并，同步新版协议拆分重构，并修复以下 bug：

#### 🔴 Critical（编译错误 / 崩溃）

| 修复 | 文件 | 描述 |
|------|------|------|
| 结构体定义顺序 | `compositor.h` | `struct wjz_buffer` 移到 `wjz_shm_buffer` / `wjz_dmabuf_buffer` 之前，消除嵌入未完整类型的编译错误 |
| `wl_container_of` 误用 | `renderer.c` | 宏内变量名与外部声明冲突，改为 `wl_list_for_each` 安全遍历 |
| 每帧内存泄漏 | `gbm.c` | `wjz_gbm_get_fb()` 每次 `calloc` 新 bo 但从不释放旧的；新增 `prev_bo` / `prev_fb_id` 字段，page flip 后释放前一帧 |

#### 🟠 High（功能异常 / 资源泄漏）

| 修复 | 文件 | 描述 |
|------|------|------|
| PID 1 阻塞 | `service.c` | `reap_children()` 中 `sleep(1)` 阻塞整个 init；改为异步延迟重启队列（`PendingRestart`）+ `poll()` 超时驱动 |
| 合成定时器失效 | `compositor-native/main.c` | `wl_event_loop_add_idle` 只触发一次；改为 `schedule_composite_timer()` 自我重调度，持续 60fps |
| use-after-free | `wl-shm.c` | buffer 不持有 pool 引用，pool resize 后 buffer 的 `data` 指针悬空；新增 `ref_count` 引用计数，resize 时复制旧数据 |
| EGL 资源泄漏 | `renderer.c` | shader 编译失败时不清理已创建的 EGL surfaces / context；新增失败路径清理 |

#### 🟡 Medium（功能缺失 / 构建冲突）

| 修复 | 文件 | 描述 |
|------|------|------|
| xkb 未初始化 | `input.c` | 键盘处理依赖 `xkb_state` 但从未初始化；新增 xkb context / keymap / state 初始化 + 清理 |
| 合并重复文件 | `compositor-native/` | 删除旧版 `protocols.c`（39K）、`layer_shell.c`（7.5K）、`gesture.c`（9K），消除与新 `protocols/` 目录的重复定义 |

#### 构建结构变更

- `compositor-native/protocols.c`（单文件）→ 拆分为 `protocols/` 目录下 7 个独立协议文件
- `compositor-native/layer_shell.c` → `protocols/layer-shell.c`
- 删除 `compositor-native/gesture.c`（dead code，无外部引用）
- `meson.build` 已同步更新，无需额外修改

---

## 🖥️ 桌面设置中心（`desktop/crates/wjz-settings`）

Rust + Iced 写的独立桌面程序，界面是 Fluent 的导航栏 + 设置卡片，内容全是 WJZOS 自己的：
启动方式、帧缓冲分辨率、终端、窗口、网络、`/mnt`、`pkg`、UHCI 输入设备、触控绝对坐标。

```bash
cargo build -p wjz-settings --release
# 产物：target/release/wjz-settings.exe（单文件，字体和图标都已编进 exe）
```

- 取值写在 `%APPDATA%\WJZOS\settings.json`，改一项落盘一次，重启读回。
- **这是桌面端的独立设置程序，不驱动内核**。内核自己的设置页是终端里敲 `settings`（见 [docs/SETTINGS.md](docs/SETTINGS.md)），
  读写 `/etc/settings.conf`，挂上 ext2 后会镜像到 `/mnt/settings.conf` 并在下次启动优先读取；
  两边的键名保持一致，值是选项序号。
- 字体：正文 `WJZ UI`（Noto Sans SC 子集，OFL-1.1），图标 FluentSystemIcons（MIT），
  都用 `include_bytes!` 编进 exe，运行时不读 `assets/` 目录、也不再依赖系统里装了什么字体。
  第三方许可见 [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md)。

---

## 📄 License

MIT。随包分发的第三方字体与组件许可见 [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md)。

---

## 致谢

- [Wayland Book](https://wayland-book.com/) — Wayland 协议参考
- [DRM/KMS 文档](https://drm.pages.freedesktop.org/drm/) — 显示子系统
- [libinput 文档](https://wayland.freedesktop.org/libinput/doc/latest/) — 输入处理
- [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots) — 合成器参考实现
- [postmarketOS](https://postmarketos.org/) — PinePhone 基础系统
- [GTK](https://gtk.org/) / [libadwaita](https://gnome.pages.gitlab.gnome.org/libadwaita/) — UI 框架
