# WJZOS 0.1.22 发布说明

- **版本**：0.1.22（`WJZKernel/WJZKernel.h`：`WJZ_VERSION "0.1.22"`）
- **计划发布日期**：2027-01-01（Asia/Shanghai）
- **打包脚本**：`tools/make_release.py`；源码备份脚本：`tools/backup_source.py`

> ISO 字节数与 SHA-256 已按最终候选 ISO 填入；`tools/make_release.py` 打包时会复算并写入发布包副本与 `SHA256SUMS.txt`。

## 一、亮点

- **终端集成完整 CPython 3.15.3**：终端 `python` 命令，musl static-pie，标准库以 zip 随包附带，可直接跑脚本与 REPL。
- **应用商店扩容**：可下载安装的独立 ring-3 应用共 9 项（`build-test/reg_server.py` 的 `STORE_APPS`）：
  - files（文件）、notes（备忘录）、calc（计算器）、browser（浏览器）
  - monitor（系统监视器，Rust）：只读统计 syscall 48 取任务/内存快照；终端 `ps` 增加 RSS，新增 `top`
  - keyboard（中文拼音虚拟键盘）：无声调拼音 + 容错、中英切换、候选词点选、地球菜单，已 QEMU 端到端验证通过
  - sysinfo、hello、vm
- **7-Zip 25.01**：终端内 `7zz`（static PIE，已做 IRELATIVE→RELATIVE 重打），可压缩 / 列表 / 完整性测试 / 解压；CPython 逐文件 SHA-256 比对 ALL_MATCH。
- **内核与 ABI**：3 个新 syscall（48 / 49 / 50：COMMIT / FOCUS_GET / FOCUS_SET，虚拟键盘使用）；VFS 偏移写 / rename；linux_abi 接通 rename / mkdir / rmdir / unlink 等。
- **第三方许可随包附带**：ISO 内 `/licenses/` 与 initrd `/licenses/` 携带 CPython PSF、GRUB GPL-3.0、libchewing / 7-Zip LGPL-2.1、OFL 字体、MIT 图标字体等许可文本。

## 二、升级说明（0.1.20 → 0.1.22）

- 终端内置完整 CPython 3.15.3，替代早期内嵌 Python 子集。
- 桌面应用分层调整：带 UI 的应用从镜像内置改为经应用商店下载安装；本版新增系统监视器、中文拼音虚拟键盘、`7zz` 归档工具。
- 新增 syscall 48 / 49 / 50；VFS 偏移写与 rename；linux_abi 文件操作类系统调用接通。
- 第三方许可文本随 ISO / initrd 一并附带。
- **升级方式**：本版为 Live ISO 发行；在 QEMU 或真机上直接启动新 ISO 即可。应用与设置的持久化依赖外置 ext2 磁盘，未挂盘时装入内存盘、重启丢失。

## 三、验证摘要（已实测项与证据）

### 3.1 已闭环

| 项目 | 结果 | 证据路径（相对仓库根） |
|---|---|---|
| 7-Zip 25.01：版本 / 压缩 / 列表 / 测试 / 解压 / SHA-256 一致 | 全部通过，CPython 比对 ALL_MATCH | `worklines/7zip/verify/qemu_7zz_run.log`；完整串口 `worklines/7zip/verify/7zz-session.log`；分段 `worklines/7zip/verify/segments/` |
| 商店应用安装与运行（files / notes / calc / browser / sysinfo / hello / vm） | 通过 | `worklines/apps/verify/qemu_apps_run.log`、`worklines/apps/verify/apps-session.log`、`worklines/apps/verify/gui-store-session.log`；截图 `worklines/apps/verify/segments/` |
| 系统监视器 monitor：任务 / 内存只读快照 | 通过 | `worklines/apps/verify/qemu_monitor_run.log` |
| 中文拼音虚拟键盘 keyboard：nihao→你好、zaijian→再见、容错 niaho、候选点选、English 切换、退格、保存、重启持久化 | 阶段 B+C 端到端通过；主线回归通过（store install keyboard/monitor、notes 输入、7-Zip ALL_MATCH、CPython hello.py、ps/top/mem、二次启动持久化） | `worklines/apps/verify/REPORT-keyboard.md`；串口 `worklines/apps/verify/keyboard-session-a.log`、`worklines/apps/verify/keyboard-session-b.log` |
| 终端可点击交互：`help` 命令名点击填入并执行；`ls` 目录项（含 `..`）点击 `cd`（含空格路径自动加引号）并清屏刷新；普通文件不触发；与桌面/键盘不冲突 | 通过（A/B/C/D 空格/F + 输入修复） | `worklines/regression/REPORT-main-0.1.22.md` 第八章；`worklines/click/REPORT.md` §8/§9 |
| 内置浏览器 v2：地址栏导航（自动补 `http://`）、抓取与中英文渲染、链接跳转、后退/前进/刷新、滚动（j/k）、错误页提示 | 通过；纯文本浏览器（无 JS/CSS 布局/图片），非 200 状态码不可区分，公网 HTTP/HTTPS 未实测 | `worklines/firefox/REPORT-browser-v2.md` §9；`worklines/regression/REPORT-main-0.1.22.md` 第八章 |
| 输入符号表修复：`drivers/input.c` Shift 数字符号表顺序（`)!@#$%^&*(` → `!@#$%^&*()`） | 通过；实测 `python -c "print((1+2)*3)"` 输出 9 | `worklines/regression/REPORT-main-0.1.22.md` 第八章 |

### 3.2 明确未交付 / 基线不可行

- **Node.js**：本轮不能交付端到端运行；仅打通“静态 PIE C++ 用户态程序装载运行”这一前置环节。结论与阻滞点见 `worklines/node/REPORT.md`。
- **Firefox / Gecko**：当前 0.1.22 基线不可行（动态 ELF 装载、BSD socket 网络层、真实线程、图形 / 内存预算四道硬缺口），本轮未打通，无 Firefox 运行证据。结论见 `worklines/firefox/REPORT-v2.md`。
- **观察项**：全量回归中监视器应用曾出现 1 次用户态异常帧（RIP=0），重试未复现；静态审查 syscall 48/monitor 无越界，风险评级中低。见 `worklines/monitorfix/REPORT.md`。
- **未闭环**：中文目录点击的现场复测受阻于 CPython `os.mkdir` 挂起（独立问题，非 click 缺陷，隔离线已证逻辑）。
- 内置浏览器 v2 为纯文本浏览器：无 JS/CSS 布局/图片，非 200 状态码不可区分，公网 HTTP/HTTPS 未实测。

## 四、ISO 校验和

- ISO 文件：`wjzos-0.1.22.iso`
- 字节数：`136073216`（约 129.8 MB）
- SHA-256：`5bed57d60158a998d9c3bc51a6b7d7df6221badd0e2ec1d234798b431806d2fa`
- 校验方式：在发布包目录执行 `sha256sum -c SHA256SUMS.txt`（Windows 可用 `certutil -hashfile wjzos-0.1.22.iso SHA256` 人工核对）。

## 五、第三方许可

- 组件清单与义务说明：`THIRD-PARTY-NOTICES.md`
- 许可全文目录：`licenses/`（CPython PSF、GRUB GPL-3.0、libchewing / 7-Zip LGPL-2.1、OFL-1.1 Noto Sans SC、MIT Fluent 图标字体、GNU Unifont OFL-1.1 / GPLv2+ 字体例外），共 9 个许可文本
- 内嵌点阵字体 `font_cjk.bin` 已改用 **GNU Unifont 18.0.02** 生成（OFL-1.1 / GPLv2+ 字体例外，生成脚本 `tools/genfont_open.py`），许可文本随 ISO `/licenses/` 与 initrd `/licenses/` 附带。

## 六、发布包内容（`make_release.py` 产出）

```
release/0.1.22/
  wjzos-0.1.22.iso              # 启动 ISO
  README.md
  docs/RELEASE-0.1.22.md        # 本文件（ISO size / sha256 占位已填入）
  THIRD-PARTY-NOTICES.md
  licenses/                      # 第三方许可全文
  SHA256SUMS.txt                 # ISO、许可文件、文档的 SHA-256
  release-info.json              # 版本 / 日期 / size / sha256 / 文件清单
```
