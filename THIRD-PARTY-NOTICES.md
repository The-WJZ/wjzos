# 第三方组件与许可清单（THIRD-PARTY-NOTICES）

适用版本：WJZOS 0.1.22（混合 ISO / initrd 发行包）
盘点日期：2026-12-27
盘点范围：`build-test/mkinitrd.sh`、`build-test/mkhybrid.sh` 打包清单、`build-test/initrd-root`、`build-test/iso-tree`、`build-test/esp-tree`、内核 `WJZKernel` 内嵌源码/数据，以及 initrd `/bin/7zz` 的打包源 `build-test/assets/7zip/7zz`。

## 0. 总览

WJZOS 本体（内核、引导、终端、自研用户态应用）采用 **MIT**，见仓库根目录 `LICENSE`。
0.1.22 发行包内实际携带的第三方组件如下：

| # | 组件 | 版本 | 许可证 | 发行包内位置 | 主要义务 |
|---|------|------|--------|--------------|----------|
| 1 | GNU GRUB（引导加载器） | 2.06（模块树/EFI：Ubuntu 22.04 `grub2` 2.06-2ubuntu14.8；`boot_hybrid.img`：Debian 12 `grub-pc-bin` 2.06-13+deb12u2） | GPL-3.0-or-later（字体 `unicode.pf2` 派生自 GNU Unifont：OFL-1.1 / GPLv2+例外） | ISO `/boot/grub/`、`/efi.img`（`EFI/BOOT/BOOTX64.EFI`）、`boot_hybrid.img`、`eltorito.img`、`unicode.pf2` | 附 GPL-3.0 与 Unifont 许可全文；提供对应源码；保留版权/免责声明 |
| 2 | CPython（解释器 + 标准库） | 3.15.3（musl static-pie） | PSF License 2.0（含历史 BeOpen / CNRI / CWI 条款；另见文件内 0BSD 条款） | initrd `/python/python`、`/python/lib/python315.zip` | 保留 PSF 版权与许可声明；附 LICENSE 全文；对修改提供变更摘要 |
| 3 | libchewing（中文输入法，内核内嵌源码 + 词库） | 上游 libchewing（2014 前后快照，见源码头注） | LGPL-2.1-or-later | 内核镜像内嵌：`WJZKernel/chewing/`、`WJZKernel/chewing_data/`（`dictionary.dat`、`index_tree.dat`、`pinyin.tab`、`symbols.dat`、`swkb.dat`） | 附 LGPL-2.1 全文；显著标注使用了该库；提供对应源码（含可重链接信息）；修改处标注 |
| 4 | 7-Zip（`7zz` 静态二进制，已入 initrd） | 25.01 (x64) | 主体 LGPL-2.1-or-later；部分代码 BSD-3-Clause、BSD-2-Clause；附带 unRAR 限制 | initrd `/bin/7zz`（打包源 `build-test/assets/7zip/7zz`，4,070,224 字节） | 二进制再分发须随附许可说明（含 LGPL/BSD 文本与 unRAR 限制声明）；提供对应源码 |
| 5 | Fluent UI System Icons（图标字体） | Resizable 版 | MIT（© Microsoft Corporation） | `desktop/crates/wjz-settings/assets/fonts/FluentSystemIcons-Resizable.ttf`（嵌入 wjz-settings 二进制） | 保留版权声明与 MIT 许可全文 |
| 6 | WJZ UI 字体（Noto Sans SC 子集化、改名） | 400 / 500 字重 | SIL OFL 1.1 | `desktop/crates/wjz-settings/assets/fonts/wjz-ui-regular.ttf`、`wjz-ui-medium.ttf`（嵌入 wjz-settings 二进制） | 保留 OFL 全文与版权；不得单独售卖；保留 Reserved Font Name 相关条款 |
| 7 | GNU Unifont（内核内嵌点阵字体 blob `font_cjk.bin`） | 18.0.02 | 双许可：SIL OFL 1.1 / GPLv2-or-later + GNU 字体嵌入例外 | 内核镜像内嵌：`WJZKernel/font_cjk.bin`（270,704 字节；`font_data.S` `.incbin`）；由 `tools/genfont_open.py` 从 Unifont `.hex` 点阵生成 | 附 OFL 与 GPLv2+例外两份许可全文；保留版权/来源；OFL 下不得单独售卖字体 |
| 8 | QuickJS（单线程 JS 脚本引擎，不是 Node.js） | 2026-06-04（musl static-pie，已禁用 os.Worker/REPL） | MIT（© Fabrice Bellard, Charlie Gordon） | initrd `/bin/quickjs`（打包源 `worklines/node/engines/quickjs/out/quickjs`） | 附 MIT 许可全文与版权声明；见 §4.1 |

> 许可全文见同目录 `licenses/`。本文件与 `licenses/` 目录应一并进入发行包（建议放到 ISO `/licenses/` 或 `/etc/licenses/`，并在系统“关于/许可”界面可查看）。

---

## 1. GNU GRUB（引导加载器）

- **版本 / 来源**：GRUB 2.06，两部分来源不同：
  - `x86_64-efi` / `i386-pc` 模块树与 `BOOTX64.EFI`：Ubuntu 22.04 `grub2` 2.06-2ubuntu14.8（版本串实测自 `boot/grub/x86_64-efi/modinfo.sh`：`grub_version="2.06"`、`grub_package_version="2.06-2ubuntu14.8"`），自模板 ISO 的 GRUB2 救援树抽取。
  - `boot_hybrid.img`：Debian 12 (bookworm) `grub-pc-bin_2.06-13+deb12u2_amd64.deb`（来源见 `build-test/mkprep.py` 内 `DEB_URLS`）。
  - 上游主页：https://www.gnu.org/software/grub/
  - 上游源码：https://ftp.gnu.org/gnu/grub/
  - Ubuntu 源码包：https://launchpad.net/ubuntu/+source/grub2
  - Debian 源码包：https://sources.debian.org/src/grub2/2.06-13+deb12u2/
- **许可证**：GNU GPL-3.0-or-later（全文：`licenses/GRUB-GPL-3.0.txt`）。
- **打包位置**：ISO `/boot/grub/i386-pc/`、`/boot/grub/x86_64-efi/`、`/boot/grub/grub.cfg`、`menu.cfg`、`/boot/grub/fonts/unicode.pf2`；`/efi.img` 内 `EFI/BOOT/BOOTX64.EFI`；系统区 `boot_hybrid.img`；`i386-pc/eltorito.img`。
- **义务与遵守情况**：
  - 随发行包附带 GPL-3.0 全文（已放入 `licenses/GRUB-GPL-3.0.txt`）。
  - 对外提供 GRUB 对应版本源码（上方源码包地址；WJZOS 未修改 GRUB 本体，仅重新打包其模块与镜像）。
  - 保留版权与“无担保”声明（GPL 第 4 节）。
- **已核查（2026-12-29）**：`unicode.pf2`（2,392,289 字节）PF2 头内家族名为 **"Unifont"**（"Unifont Regular 16"，16px），**派生自 GNU Unifont**，并非 DejaVu；许可沿用 GNU Unifont 双许可（SIL OFL 1.1 / GPLv2-or-later + 字体嵌入例外，全文见 `licenses/Unifont-OFL-1.1.txt`、`licenses/Unifont-GPL2-exception.txt`）。pf2 文件内未嵌入 Unifont 版本号，具体版本无法仅凭本地文件确认（与 §6.2 的 `font_cjk.bin` 所用 Unifont 18.0.02 可能不同批次）。GRUB 程序本体许可见本节上方 GPL-3.0。

## 2. CPython 3.15.3（解释器 + 标准库）

- **文件位置**：initrd `/python/python`（静态-pie 可执行文件，约 11.6 MiB）、`/python/lib/python315.zip`（标准库，约 13.2 MiB，2887 个条目）。
- **来源**：
  - 主页：https://www.python.org/
  - 源码仓库（tag `v3.15.3`）：https://github.com/python/cpython/tree/v3.15.3
  - 官方 LICENSE：https://raw.githubusercontent.com/python/cpython/v3.15.3/LICENSE
- **许可证**：Python Software Foundation License Version 2.0；历史代码另载有 BeOpen Python 2.0、CNRI 1.6.1、CWI 0.9.0–1.2 条款；文档示例代码另以 0BSD 双许可。全文：`licenses/CPython-LICENSE.txt`。
  - 二进制内版权字符串（实测）：`Copyright (c) 2001 Python Software Foundation`、`Copyright (c) 2000 BeOpen.com`、`Copyright (c) 1995-2001 Corporation for National Research Initiatives`、`Copyright (c) 1991-1995 Stichting Mathematisch Centrum, Amsterdam`。
- **义务与遵守情况**：
  - 随包保留 PSF 版权声明与 LICENSE 全文（已放入 `licenses/CPython-LICENSE.txt`）。
  - 若对 CPython 本体做了修改，派生作品中需附变更摘要（PSF 许可第 3 节）。
  - 标准库 zip 经盘点为纯 Python 代码，`site-packages/` 为空，未附带第三方 Python 包。
- **已核查（2026-12-29）**：CPython 二进制 `build-test/pyassets/python`（12,142,688 字节，ELF 64-bit PIE，无 `.symtab`；`python315.zip` 内 `lib-dynload/` 仅含 README、无 `.so`）经版本串/错误串/符号字符串核对，静态内建的第三方库如下（本轮已补齐许可全文到 `licenses/`）：

| 内建配套库 | 版本（判定依据） | 许可证 | 许可文本 |
|---|---|---|---|
| zlib | 1.2.11（`deflate 1.2.11 ...` 版本串） | zlib License | `licenses/zlib-LICENSE.txt` |
| expat | 2.11.0（`expat_2.11.0`） | MIT | `licenses/expat-LICENSE.txt` |
| bzip2 | 1.0.8（`1.0.8, 13-Jul-2019`） | bzip2 原版许可（BSD 风格） | `licenses/bzip2-LICENSE.txt` |
| XZ Utils liblzma | 5.2.5（版本串 + LZMA 消息，置信度中） | 公有领域 / LGPL-2.1-or-later | `licenses/liblzma-LICENSE.txt` |
| SQLite | 3.37.2（`3.37.2` + `sqlite3_H` + FTS5 串） | 公有领域 | `licenses/sqlite3-LICENSE.txt` |
| libffi | 版本未知（`libffi` / `ffi_prep_cif` / 闭包跳板串） | MIT | `licenses/libffi-LICENSE.txt` |
| Zstandard (zstd) | 1.4.8（_zstd 模块串 + 邻近版本串，归属置信度中） | BSD-3-Clause | `licenses/zstd-LICENSE.txt` |

  - **未启用**：OpenSSL（SSL/X509/TLS/PEM 串命中 0）、mpdecimal（`mpd_`/`MPD_` 命中 0，`decimal` 走纯 Python 回退）—— 无需附其许可。
  - 证据与核对脚本：`worklines/licenses/REPORT.md`、`worklines/licenses/verify/`。

## 3. libchewing（中文输入法，内核内嵌）

- **文件位置**：
  - 源码：`WJZKernel/chewing/include/`、`WJZKernel/chewing/src/`（经 `chewing_port.c` 接入内核）。
  - 词库数据：`WJZKernel/chewing_data/dictionary.dat`（1.16 MiB）、`index_tree.dat`（2.37 MiB）、`pinyin.tab`、`symbols.dat`、`swkb.dat`，由 `chewing_data.S` 以 `.incbin` 嵌入内核镜像。
- **来源**：上游项目 libchewing：https://github.com/chewing/libchewing
  - 源码头注：Copyright (c) 1999–2001 Lu-chuan Kung、Kang-pen Chen；Copyright (c) 2004–2014 libchewing Core Team。
  - 数据文件为 libchewing 自带的词库/键盘表数据，随库同许可发布。
- **许可证**：GNU LGPL-2.1-or-later（全文：`licenses/LGPL-2.1.txt`，取自本地 `WJZKernel/chewing/COPYING`）。
- **义务与遵守情况**：
  - 随包附带 LGPL-2.1 全文（已放入 `licenses/LGPL-2.1.txt`）。
  - 内核静态链接了 libchewing（LGPL 第 6 节下的组合作品）：需在发行物中显著注明“本系统内嵌 libchewing，由 LGPL-2.1-or-later 授权”，并提供对应源码。WJZOS 源码仓库（含 `chewing/` 目录）即作为源码对外提供地址；对外发布时确认仓库公开可访问（`https://github.com/The-WJZ/wjzos`）。
  - 对 libchewing 做过的移植/裁剪改动（`chewing_port.c`、`plat_*` 适配）应在源码中以显著注释标注改动与日期（LGPL 第 2(b) 节）。
- **已核查（2026-12-29）**：
  - 源码：`WJZKernel/chewing/` 各 `.c/.h` 版权头注为 `Copyright (c) 1999–2001 Lu-chuan Kung / Kang-pen Chen` 与 `Copyright (c) 2004–2014 libchewing Core Team`；仓库内无 `config.h`/`configure.ac`/版本宏，**无法从本地文件确认具体发行 tag**，按“2014 年快照（commit 级版本待复核）”记录。`COPYING`（26,530 字节）为 GNU LGPL-2.1（1999 版）全文。
  - 词库数据：`WJZKernel/chewing_data/` 下 5 个文件（`dictionary.dat` 1,217,671 B、`index_tree.dat` 2,485,416 B、`pinyin.tab` 692 B、`symbols.dat` 967 B、`swkb.dat` 154 B），文件本体为裸数据、无嵌入许可头；它们对应上游 libchewing 自带的数据文件（2014 前后 libchewing 仓库内 `data/` 生成物），随库以 **LGPL-2.1-or-later** 分发。若日后替换为独立 `chewing-data` 新数据包，须按新数据包许可另行核对。
  - 处置：按 LGPL-2.1-or-later 分发，全文复用 `licenses/LGPL-2.1.txt`；数据许可与代码一致（均 LGPL-2.1-or-later）。

## 4. 7-Zip（`7zz`，已入 initrd 随 ISO 分发）

- **现状（实测）**：`7zz` 已合入打包，位于 initrd `/bin/7zz`（4,070,224 字节；打包源 `build-test/assets/7zip/7zz`，由 `mkinitrd.sh` 拷贝）；许可文本随 initrd `/licenses/` 与 ISO `/licenses/` 分发。旧的隔离验证目录 `worklines/7zip/dist/`（含 `7zz.orig`）不再作为打包来源。
- **版本**：`7-Zip (z) 25.01 (x64) : Copyright (c) 1999-2025 Igor Pavlov : 2025-08-03`（实测字符串）。
- **来源**：
  - 主页：https://www.7-zip.org/
  - 源码仓库：https://github.com/ip7z/7zip
  - SDK 许可说明：https://www.7-zip.org/sdk.html
- **许可证**：
  - 主体代码：GNU LGPL-2.1-or-later（LGPL 全文见 `licenses/LGPL-2.1.txt`）。
  - 部分代码：BSD-3-Clause（LZFSE、ZSTD 解压，Apple / Facebook 版权）、BSD-2-Clause（XXH64，Yann Collet 版权）。
  - **unRAR 限制**：RAR 解压引擎基于 Alexander Roshal 的 unRAR 源码；该代码**不得用于重制 RAR 压缩算法**；若以独立形式或并入其他软件分发修改后的 unRAR 源码，必须在文档与源码注释中明确声明这一限制。
  - 完整许可与版权声明：`licenses/7-Zip-LICENSE.txt`（取自 https://www.7-zip.org/license.txt）。
- **义务与遵守情况**：
  - 二进制再分发时，必须在发行包文档/许可目录中复现上述许可信息（LGPL、BSD-3、BSD-2、unRAR 限制与版权人）。
  - 对外提供 7-Zip 对应版本源码（上方源码仓库地址）。
  - 本条目已在 initrd `/licenses/` 与 ISO `/licenses/` 的许可目录中列出。
- **已核查（2026-12-29，静态链接依赖核对）**：
  - 两处副本 SHA256 一致：`0FA899543B083583471A6E9C3BE3801FDB4C08C6BF489D7F906F2D9A1E00CE6A`（`build-test/assets/7zip/7zz`、`build-test/initrd-root/bin/7zz`，各 4,070,224 字节）。
  - ELF 64-bit PIE；动态段**无 `NEEDED`、无 `PT_INTERP`**；重定位仅 `R_X86_64_RELATIVE` × 9675 + `R_X86_64_NONE` × 1；无外部未定义（UND）符号，即 7zz PIE 自身不含动态外部依赖。
  - 字符串扫描未发现 OpenSSL/libssl/libcrypto、zlib、bzip2、liblzma、zstd、xxHash、LZFSE 等第三方压缩/加密库；包内编解码（LZMA、AES、SHA、Deflate、BCJ、RAR 签名识别）均为 7-Zip 自带代码或静态内嵌运行时；7-Zip 自身的 LGPL / BSD / unRAR 声明见 `licenses/7-Zip-LICENSE.txt`。
  - 运行时说明：该二进制静态内嵌 glibc 与 C++ 运行时（libstdc++ / libgcc）；libstdc++/libgcc 适用 GPL-3.0-or-later + GCC Runtime Library Exception（允许随二进制分发而不使整体受 GPL 覆盖），本清单按“静态运行时”记录，不单列全文（如需，可按 GCC 官方 COPYING.RUNTIME 附录）。
  - 证据：`worklines/licenses/verify/7zz.strings.txt`、`worklines/licenses/REPORT.md` C 节。

## 4.1 QuickJS 单线程脚本引擎（`/bin/quickjs`，已入 initrd 随 ISO 分发）

- **定位**：WJZOS 0.1.22 自带的轻量 JavaScript 脚本引擎（**不是 Node.js**，不提供 npm / 事件循环网络 / 子进程 / 原生模块加载）。
- **版本 / 来源**：QuickJS `2026-06-04`（https://bellard.org/quickjs/ 、https://github.com/bellard/quickjs ）。构建：zig 0.13.0 `x86_64-linux-musl` 静态 PIE，仅编译 `qjs.c quickjs-libc.c quickjs.c libregexp.c libunicode.c cutils.c dtoa.c`，关闭 `os.Worker`（本机无 pthread/clone），去掉交互 REPL，保留脚本执行与 `std/os` 常用模块。
- **许可证**：MIT（Copyright (c) 2017-2021 Fabrice Bellard, Charlie Gordon）；全文 `licenses/QuickJS-LICENSE.txt`。
- **发行包内位置**：initrd `/bin/quickjs`（由 `mkinitrd.sh` 从 `worklines/node/engines/quickjs/out/quickjs` 拷贝；工作副本源码见 `worklines/node/engines/quickjs/quickjs-2026-06-04/`，已随包附带许可文本与修改说明：禁用 worker、移除 REPL）。
- **义务**：随包附带 MIT 许可全文与版权声明；本文件与本条即显著标注。

## 5. Fluent UI System Icons（图标字体）

- **文件**：`desktop/crates/wjz-settings/assets/fonts/FluentSystemIcons-Resizable.ttf`（1.47 MiB）。
- **用途**：设置界面导航 / 卡片图标（码位见 `wjz-settings/src/model.rs`）。
- **来源**：https://github.com/microsoft/fluentui-system-icons
- **许可证**：MIT，Copyright (c) Microsoft Corporation。全文：`licenses/MIT-FluentSystemIcons.txt`。
- **义务**：在分发的二进制/文档中保留版权声明与 MIT 许可全文。

## 6. 字体：WJZ UI 矢量字体、内核点阵字体（GNU Unifont）

### 6.1 WJZ UI 矢量字体（wjz-ui-regular / medium）

- **文件**：`desktop/crates/wjz-settings/assets/fonts/wjz-ui-regular.ttf`、`wjz-ui-medium.ttf`（各约 347 KB）。
- **来源与处理**：Noto Sans SC（Google / Adobe）变量字体，在 wght=400 / 500 实例化后按界面实际字符集子集化，并改名为 “WJZ UI”。
  - Noto CJK 上游：https://github.com/notofonts/noto-cjk
- **许可证**：SIL Open Font License 1.1。全文：`licenses/OFL-1.1-NotoSansSC.txt`。
- **义务与遵守情况**：
  - 保留 OFL 全文与原始版权声明。
  - 不得单独售卖字体；已重命名，不再沿用原字体名（满足 Reserved Font Name 条款）。
  - 界面新增字符后需重跑子集化脚本（见 `assets/fonts/LICENSES.md`）。

### 6.2 内核内嵌点阵字体 `font_cjk.bin`（GNU Unifont 18.0.02，合规风险已解决）

- **文件**：`WJZKernel/font_cjk.bin`，270,704 字节；SHA256 `ef4a06562ec1af92e9a656d0383abf2649845c35a49c0710f30fd9666ec4ef50`；`font_data.S` 以 `.incbin` 嵌入内核镜像。
- **来源**：GNU Unifont 18.0.02，取其 `font/precompiled/unifont-18.0.02.hex` 16×16 点阵（`.hex` 本身即点阵十六进制，未做字体栅格化）。
  - TUNA 镜像下载：https://mirrors.tuna.tsinghua.edu.cn/gnu/unifont/unifont-18.0.02/unifont-18.0.02.tar.gz
  - 上游主页：https://unifoundry.com/unifont/index.html
- **生成方式**：由 `tools/genfont_open.py` 生成（仅依赖 Python 标准库），产物布局与 `WJZKernel/font.c` 一致：95 个 8×16 ASCII 字模 + CJK 码点表（16×16，1bpp）。旧脚本 `tools/genfont.ps1` 已加 `[DEPRECATED 2026-12-27]` 标注，禁止再用其产出发布字库。
- **许可证（双许可，可任选其一遵守）**：
  1. SIL Open Font License 1.1；
  2. GNU GPLv2-or-later，附带 GNU 字体嵌入例外（将字体或未改动部分嵌入文档/系统时，字体本身不导致成品被 GPL 覆盖）。
  - 许可全文：`licenses/Unifont-OFL-1.1.txt`、`licenses/Unifont-GPL2-exception.txt`（由 `mkinitrd.sh` / `mkhybrid.sh` 打入 initrd `/licenses/` 与 ISO `/licenses/`；当前旧构建副本待重新打包，见 §10 注）。
  - 备注：Unifont 包内 jiskan16 两个 `.hex` 为公有领域，本次未使用；本次仅使用 `unifont-18.0.02.hex`。
- **与旧字库差异（字库线 QEMU 验证通过）**：CJK 码点由 7490 个降至 7477 个；丢弃的 13 个为 P936（私用区）码位；其余非空字模 **0 缺字**。
- **义务与遵守情况**：
  - 两份许可全文已随包附带（见上）。
  - OFL 下：不得单独售卖字体；如再分发修改后的字体需遵守 OFL 改名/声明规则；保留原始版权与许可声明。
  - GPLv2+例外下：字体作为位图数据嵌入内核，不触发内核整体 GPL 化；保留例外条款与版权声明。
  - 旧方案（Windows simsun/msyh/simhei 渲染派生位图）已废弃，不再进入任何发布产物。

## 7. 自研组件与“无第三方”声明

- **Rust 用户态应用**：
  - `userapps`（crate `wjzapps`，静态库 `libwjzapps.a`，提供 files / notes / calc / store 应用）：`Cargo.toml` 无 `[dependencies]`，`Cargo.lock` 仅含 `wjzapps` 自身。
  - `WJZKernel/ruststore`（crate `wjzstore`）：`Cargo.toml` 无 `[dependencies]`，`Cargo.lock` 仅含 `wjzstore` 自身。
  - 结论：**这两个随包 Rust 二进制没有引入第三方 crate**。
- **内核 C 代码与 initrd 内 ELF 应用**（`hello`、`sysinfo`、`vm`、`settings`、`store`、`browser`、`files/notes/calc` 等）：除第 3 节的 libchewing 外，仓库内未检出其他第三方版权头注；SHA-256 / TLS 等实现为自研，算法常量（NIST FIPS 标准）不受版权限制。
- **主机端 wjz-settings（Iced Rust 桌面版）**：`desktop/crates/wjz-settings` 依赖 `iced`、`serde`、`serde_json` 等（见根 `Cargo.lock`）。这些依赖是**主机端开发/打包依赖，不进入 WJZOS 0.1.22 发行包**；若日后把该桌面版作为独立二进制分发，必须用 `cargo-about` 或 `cargo-deny` 另行导出其全部 crate 许可清单并随包附带。
- **已核查素材（2026-12-29）**：`icos/` 目录共 **99 个 `.ico`**（非 100），仓库内未附版权或许可声明。经核对：`build-test` 脚本、`WJZKernel` C/H、`userapps`/`ruststore` 源码中均无 `icos`/`.ico` 引用；`build-test/initrd-root`、`iso-tree`、`esp-tree`、`ui-build` 内 `.ico` 文件数为 **0**；`reg_server.py` 中的 `.ico` 仅是 HTTP MIME 表与 `/favicon.ico` 路由，与素材目录无关。结论：**`icos/` 未进入 0.1.22 ISO/initrd 或任何发行二进制，仅为开发期素材，当前不构成发行义务**。如后续打包这些图标，须先确认来源或替换为自制图标并补许可条目；在确认来源前不要随发行物分发。

## 8. 未随包分发的开发期第三方（仅记录，当前不构成发行义务）

下列内容位于工作区/隔离目录/构建工具链中，**未进入 0.1.22 ISO 或 initrd**，列出以防误打包：

- `build-test/tunnelmole/`、`build-test/cloudflared-parts/`、`build-test/qw-xtermpty/`：内网穿透/调试工具及其 `node_modules`（开发期使用）。
- `ClassIsland-master/`：历史参考代码，未编译进发行物。
- `site/vnc/`、`site/`：官网前端（含 `pako` 等前端库），不属于操作系统镜像；官网另行发布时按其自身许可处理。
- `worklines/node/`、`worklines/firefox/`、`worklines/keyboard/` 内的隔离构建/验证产物：对应软件尚未合入发行包；合入时需重新核对许可。`worklines/7zip/` 为旧隔离验证目录，不再作为打包来源（现行打包源为 `build-test/assets/7zip/7zz`，见 §4）。
- 构建工具链（clang/LLVM、lld、Python、xorriso、7-Zip 打包器、QEMU 等）为构建环境，不随操作系统镜像分发。

---

## 9. 发布前核对清单（Checklist）

- [x] **GRUB**：`licenses/GRUB-GPL-3.0.txt` 已随包；GRUB 版本源码包地址可访问；`unicode.pf2` 字体已核对为 GNU Unifont 派生（§1）。
- [x] **CPython**：`licenses/CPython-LICENSE.txt` 已随包；静态链接的第三方 C 扩展已逐项核对并补齐 7 份许可全文（zlib/expat/bzip2/liblzma/sqlite3/libffi/zstd，§2）；OpenSSL、mpdecimal 未内建。
- [x] **libchewing**：`licenses/LGPL-2.1.txt` 已随包；发行物中有“内嵌 libchewing (LGPL-2.1-or-later)”的显著标注；源码仓库公开可访问；移植改动已在源码注释标注；代码/数据版本与许可已核查（§3）。
- [x] **7-Zip**：`7zz` 已入 initrd `/bin/7zz`；`licenses/7-Zip-LICENSE.txt` 与 `licenses/LGPL-2.1.txt` 已随包；unRAR 限制已写入文档；提供 7-Zip 源码地址。
- [x] **7-Zip 遗留核对**：`7zz` 静态依赖已核对（无 NEEDED/INTERP/UND；未发现第三方压缩加密库，§4）。
- [x] **内核点阵字体（Unifont）**：`font_cjk.bin` 已由 GNU Unifont 18.0.02 重新生成并 QEMU 验证；`licenses/Unifont-OFL-1.1.txt`、`licenses/Unifont-GPL2-exception.txt` 已随包；旧 Windows 字体派生方案已废弃。
- [x] **其他字体**：Fluent 图标 MIT 全文、Noto Sans SC OFL 全文已随包。
- [x] **Rust 依赖复核**：`userapps` / `ruststore` 的 `Cargo.lock` 无第三方 crate；主机端 wjz-settings 不参与发行。
- [x] **图标素材**：`icos/` 99 个 `.ico` 已核对未进入发行物（0 个 .ico 于 initrd/iso/esp/ui-build，源码无引用），仅开发期素材（§7）。
- [x] **打包核对**：2026-12-30 已核对最终构建 ISO 与 initrd：`iso-tree/licenses/` 17 个文件、`initrd-root/licenses/`（initrd.cpio）17 个文件；`/bin/quickjs` 1,239,480 B、`/etc/hello.js` 397 B、`/etc/nodeshim.js` 约 650 B、`/bin/7zz` 4,070,224 B、`/python/python` 12,142,688 B 均在包内；`licenses/README.md` 列出的 16 份许可文本全部随包，无 §8 开发期工具混入。
- [x] **内置根 CA 信任锚**：`WJZKernel/tls_roots.h` 内嵌 6 个公开根证书 DER（DigiCert Global Root G2、GTS Root R1、ISRG Root X1/X2、SSL.com TLS ECC/RSA Root CA 2022），取自本机 `ca-bundle.crt`，仅作为信任锚数据，不包含第三方 TLS 库代码；`tls_x509.c` 的 SHA-256/384、大数、ECDSA/RSA 与 ASN.1 解析均为自研实现，未链接 OpenSSL。
- [x] **图形化渲染引擎与图像解码（自研，无第三方代码）**：`build-test/user/browser_gfx.c`（CSS 解析/布局/绘制）、`build-test/user/img_decode.c`（PNG/BMP/JPEG baseline 解码）、`WJZKernel/fb.c` 的 `WJZKernel_fb_blit_565` 均为本项目自研实现，未链接 libjpeg/libpng/stb 等第三方库；内嵌的放大镜/麦克风/相机/微软四色方块图标为代码内几何绘制，不含外部素材。
- [x] **源码对应**：官网 `site/index.html` 的 `#licenses` 区块与 `site-public/dist/index.html`（由 `site-public/build-public.py` 生成）已列出 GRUB、CPython、libchewing、7-Zip、Unifont、QuickJS 源码地址及 WJZOS 自身仓库 `https://github.com/The-WJZ/wjzos`。

## 10. 随包必须附带的许可文件清单（建议放 ISO `/licenses/` 或 initrd `/licenses/`）

`mkinitrd.sh` 拷贝 `licenses/*.txt` 与 `licenses/README.md` 到 initrd `/licenses/`；`mkhybrid.sh` 拷贝 `licenses/*` 到 ISO `/licenses/`。当前 `licenses/` 目录共 16 个文件：

| 许可文件 | 覆盖组件 | 来源 |
|---|---|---|
| `licenses/CPython-LICENSE.txt` | CPython 3.15.3 | CPython 官方 LICENSE（tag v3.15.3） |
| `licenses/GRUB-GPL-3.0.txt` | GNU GRUB 2.06 | GNU GPL-3.0 官方文本 |
| `licenses/LGPL-2.1.txt` | libchewing；7-Zip（主体）；liblzma（备选） | GNU LGPL-2.1 官方文本（取自本地 `WJZKernel/chewing/COPYING`） |
| `licenses/7-Zip-LICENSE.txt` | 7-Zip 25.01（LGPL/BSD-3/BSD-2/unRAR 限制） | https://www.7-zip.org/license.txt |
| `licenses/OFL-1.1-NotoSansSC.txt` | WJZ UI 矢量字体 | 本地 `assets/fonts/OFL-NotoSansSC.txt` |
| `licenses/MIT-FluentSystemIcons.txt` | Fluent 图标字体 | 本地 `assets/fonts/MIT-FluentSystemIcons.txt` |
| `licenses/Unifont-OFL-1.1.txt` | GNU Unifont 18.0.02 / GRUB unicode.pf2（OFL 1.1 一份） | Unifont 18.0.02 包内 OFL 文本 |
| `licenses/Unifont-GPL2-exception.txt` | GNU Unifont 18.0.02 / GRUB unicode.pf2（GPLv2-or-later + 字体嵌入例外一份） | Unifont 18.0.02 包内 COPYING 文本 |
| `licenses/zlib-LICENSE.txt` | CPython 内建 zlib 1.2.11 | https://zlib.net/zlib_license.html |
| `licenses/expat-LICENSE.txt` | CPython 内建 expat 2.11.0 | libexpat R_2_11_0 `expat/COPYING` |
| `licenses/bzip2-LICENSE.txt` | CPython 内建 bzip2 1.0.8 | upstream bzip2 LICENSE（1.0.8） |
| `licenses/liblzma-LICENSE.txt` | CPython 内建 XZ Utils liblzma 5.2.5 | xz v5.2.5 `COPYING` |
| `licenses/sqlite3-LICENSE.txt` | CPython 内建 SQLite 3.37.2 | SQLite 公有领域声明 |
| `licenses/libffi-LICENSE.txt` | CPython 内建 libffi（版本未知） | libffi `LICENSE`（MIT） |
| `licenses/zstd-LICENSE.txt` | CPython 内建 Zstandard 1.4.8 | zstd v1.4.8 `LICENSE` |
| `licenses/QuickJS-LICENSE.txt` | QuickJS 2026-06-04（initrd `/bin/quickjs`） | QuickJS 源码包 `LICENSE`（MIT） |
| `licenses/README.md` | 许可目录索引（随包分发，便于在系统内查阅） | 本仓库 `licenses/README.md` |
| `THIRD-PARTY-NOTICES.md`（本文件） | 全部组件 | 本仓库 |

> 2026-12-29 已核对 CPython 静态内建库并补齐全部 7 份许可文本（zlib/expat/bzip2/liblzma/sqlite3/libffi/zstd）；重新执行 `mkinitrd.sh` / `mkhybrid.sh` 后会自动打入，发布前按 §9“打包核对”解包确认。
> 注：`licenses/liblzma-LICENSE.txt` 以 Public Domain 为主，同时 `licenses/LGPL-2.1.txt` 已随包可作为 LGPL 备选；`licenses/sqlite3-LICENSE.txt` 为公有领域声明（非强制附带，随目录一并分发）。
> 注：Unifont 文本已在本轮重新打包时随 initrd/ISO 打入，发布前按 §9“打包核对”解包确认。
