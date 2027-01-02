# WJZOS 项目结构

> 整理时间：2027-01-02  
> 当前发布基线：WJZOS 0.1.22（GitHub `master` 提交 `6a77b45`，ISO SHA-256 `5e3141a7167b3d3a1bc78b344b77aadea0fbcb367711bfb5e0fe06cecbc836ea`）

本文档描述 `E:\wjzos` 仓库的实际分层与各目录职责，作为开发、构建、验证和发布时的目录索引。

## 1. 总览

```
E:\wjzos\
├── WJZKernel\              # 自研 x86_64 微内核与内核内置模块（核心源码）
├── build-test\             # 当前主构建/验证流水线（MSYS2 + QEMU，产物本地生成）
│   └── user\               #   内核用户态应用源码（browser_app.c 等）
├── userapps\               # Rust 用户态应用源码
├── desktop\                # Rust 桌面组件（wjz-settings）
├── apps\ apps_ui\          # 传统/配套应用源码
├── shell\ compositor*\     # Linux 侧桌面壳与合成器源码（配套/历史方案）
├── init\ linux-compat\     # Linux 兼容层与 PID 1 组件
├── libwjz\ libwjzposix\    # WPK 核心库及 POSIX 兼容库
├── wpk\ wjzhal\ wjzipc\    # 包管理 CLI、HAL、IPC 等基础组件
├── release\0.1.22\         # 正式发布包（当前唯一对外分发的 ISO 与发布文档）
├── site\ site-public\      # 官网源站与构建后的静态发布目录
├── docs\                   # 项目文档（archive\ 为归档文档）
├── tools\                  # 构建/发布/备份工具（legacy\ 为历史脚本归档）
├── licenses\               # 第三方许可证文本
├── worklines\              # 各工作线/验证现场（已被 .gitignore 忽略，占用最大）
├── build-test\ build\ target\ promo\  # 本地构建与测试产物（不进入 Git）
├── Makefile build.sh ...   # 顶层构建入口
└── README.md LICENSE ...   # 项目说明与许可证
```

## 2. 源码目录

### 2.1 内核核心：`WJZKernel\`

| 路径 | 职责 |
|---|---|
| `main.c`、`boot.S` | 内核入口、Multiboot2 启动与初始化 |
| `mm.c`、`heap.c`、`sched.c`、`task.c`、`usermode.c` | 内存管理、调度、进程与用户态切换 |
| `vfs.c`、`initrd.c`、`ext2.c`、`virtio_blk.c` | VFS、initrd、ext2 与块设备 |
| `net.c`、`dhcp.c`、`tcp` 相关实现 | 网络协议栈与 DHCP |
| `tls.c`、`tls_x509.c`、`tls_roots.h` | TLS 1.2/1.3、X.509 证书链校验、P-256/X25519 |
| `http.c` | HTTP/1.1 与 HTTP/2（ALPN h2、SETTINGS/HEADERS/DATA、HPACK Huffman/动态表、回退） |
| `fb.c`、`font.c`、`cursor.c`、`console.c`、`term.c` | 帧缓冲、字体、光标与终端渲染 |
| `desktop.c`、`settings.c`、`account.c`、`shell.c` | 桌面壳、设置、账号与内置 shell |
| `drivers\` | 显示、输入、USB、存储、网卡、I2C 等驱动 |
| `apps\` | 内核内置应用/服务模块 |
| `ruststore\` | 应用商店（Rust） |
| `chewing\`、`chewing_data\` | 注音输入法引擎及数据 |
| `libc\` | 内核侧 C 运行库 |
| `Makefile`、`build-initrd.sh`、`linker.ld` | 内核对象编译与 initrd 构建入口 |

说明：`WJZKernel\` 下的 `*.o`、`*.elf`、`*.bin` 等为本地编译产物，已在 `.gitignore` 中忽略。

### 2.2 构建与验证流水线：`build-test\`

- 构建脚本：`kernel.sh`（重编内核）→ `mkinitrd.sh`（编用户态并打 cpio）→ `mkhybrid.sh`（混合 ISO）。
- 用户态源码：`user\browser_app.c`、`user\wjz_gui_client.c`、`user\settings_app.c` 等。
- 测试与验证：QEMU 回归脚本、`serve_browser.py`、截图/日志输出；历史归档在 `build-test\archive\`。
- 该目录中的 `wwwroot\`、`shots\`、`iso-tree\`、`esp-tree\`、`initrd-root\` 等均为生成的本地工作目录，不纳入 Git 发布追踪。

### 2.3 用户态与桌面

| 路径 | 职责 |
|---|---|
| `userapps\` | Rust 用户态桌面/应用 crate 与目标目录 |
| `desktop\crates\wjz-settings\` | Rust + Iced 的设置界面（仿 ClassIsland 视觉，自写代码） |
| `apps_ui\` | 内核图形用户态应用 C 源码（browser、files、store、settings 等） |
| `apps\` | 传统/配套 GUI 应用源码集合 |
| `apps_ui\`、`apps\`、`shell\`、`compositor\`、`compositor-native\` | 传统桌面方案与配套组件，保留源码但非当前 microkernel ISO 唯一入口 |
| `init\`、`linux-compat\` | Linux 兼容启动与系统调用层 |

### 2.4 库、包格式与基础组件

- `libwjz\`：WPK 包格式、压缩、签名、包数据库与多语言运行时。
- `libwjzposix\`、`wjzhal\`、`wjzipc\`：POSIX 兼容、HAL、IPC。
- `wpk\`：`wpk install/remove/list/info/verify` CLI。
- `apk2wpk.py`、`mkwpk.py`：WPK/APK 打包转换工具。
- `examples\`、`config\`、`base\`、`font\`、`icos\`、`iso\`、`cross\`、`vm\`、`android\`、`windows\`：示例、配置与平台配套脚本。

## 3. 交付与发布

| 路径 | 职责 |
|---|---|
| `release\0.1.22\` | 正式发布包：ISO、`README.md`、`SHA256SUMS.txt`、`release-info.json`、`THIRD-PARTY-NOTICES.md`、`licenses\`、`docs\RELEASE-0.1.22.md` |
| `site\` | 官网源文件（页面、静态资源、注册/管理页面等） |
| `site-public\dist\` | 静态发布产物（`index.html`、`release-info.json`、`wjzos.iso`） |
| `site-public\build-public.py` | 生成静态发布目录 |
| `licenses\` | 第三方许可证清单 |
| `docs\` | 技术文档与发布说明；`docs\archive\` 存放历史备份文档 |
| `tools\` | `make_release.py`、`backup_source.py`、`genfont*.py`、`wjz-log-decrypt.py` 等发布/维护工具 |

**发布事实来源**：对外发布物以 `release\0.1.22\` 和 GitHub Release `v0.1.22` 为准；注意 `build-test\wjzos-0.1.22.iso` 等构建目录文件可能被实验构建覆盖，不能直接当作正式发布物。

## 4. 工作线与本地产物

| 路径 | 说明 |
|---|---|
| `worklines\` | 多工作线现场：各子任务源码副本、验证脚本、日志和截图。当前浏览器验证在 `worklines\final\verify\`，体积约 16 GB，已被 `.gitignore` 忽略 |
| `build-test\` | 内核/QEMU 构建与测试目录，约 5.2 GB |
| `target\`、`build\` | Rust/C 构建产物，约 4.4 GB / 412 MB |
| `promo\` | 宣传片素材与生成产物，约 373 MB |
| `site-public\` | 静态站点构建产物，约 191 MB |

> 这些目录属于本地工作区，不进入 Git；清理时请先确认当前工作线是否仍在使用，不要移动正在构建中的 `build-test\` 与 `worklines\`。

## 5. 推荐工作流

1. **源码改动**：核心内核改 `WJZKernel\`，浏览器用户态改 `build-test\user\browser_app.c` 及对应构建脚本，设置/桌面 Rust 改 `desktop\` 或 `userapps\`。
2. **本地验证**：`build-test\kernel.sh` → `mkinitrd.sh` → `mkhybrid.sh`，再用单 QEMU 跑回归；浏览器验证日志与截图放 `worklines\final\verify\`。
3. **发布同步**：`tools\make_release.py` 生成 `release\0.1.22\`，`tools\build-public.py` 更新 `site-public\dist\`，再用发布脚本推送 GitHub `master`/Pages/Release 并刷新 E/C 双备份。
4. **文档归档**：项目说明与结构化文档放 `docs\`；历史临时脚本放 `tools\legacy\`，不堆在仓库根目录。

## 6. 本次整理记录（2027-01-02）

- 根目录 19 个 `temp_*.sh` 历史脚本移至 `tools\legacy\`；
- `elfsections.py`、`elfsyms.py`、`elfsyms2.py` 移至 `tools\legacy\`；
- `security-report.md`、`grammar.md` 移至 `docs\`；
- `docs\REFACTOR-PLAN.bak.md` 归档到 `docs\archive\`；
- 未改动 `WJZKernel\`、`build-test\`、`worklines\`、`release\` 中正在使用的源码和构建产物，避免影响当时进行中的浏览器图形化工作线。
