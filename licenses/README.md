# licenses/ 目录说明

本目录存放 WJZOS 发行物中所附第三方组件的许可证文本，随 initrd `/licenses/` 与 ISO `/licenses/` 一并分发。组件与义务的完整说明见上级目录 `THIRD-PARTY-NOTICES.md`。

## 一、运行时 / 工具链 / 字体许可证

| 文件 | 覆盖组件 | 许可证 |
|---|---|---|
| `CPython-LICENSE.txt` | CPython 3.15.3 解释器与标准库 | PSF License 2.0（含 BeOpen / CNRI / CWI 历史条款、0BSD） |
| `GRUB-GPL-3.0.txt` | GNU GRUB 2.06（引导加载器、模块、EFI 镜像） | GPL-3.0-or-later |
| `LGPL-2.1.txt` | libchewing（中文输入法，内核内嵌）；7-Zip 主体代码；liblzma（备选） | LGPL-2.1-or-later |
| `7-Zip-LICENSE.txt` | 7-Zip 25.01（含 LGPL、BSD-3-Clause、BSD-2-Clause、unRAR 限制与版权声明） | 多许可，见文件内分节 |
| `QuickJS-LICENSE.txt` | QuickJS 2026-06-04 单线程 JS 引擎（initrd `/bin/quickjs`，**不是 Node.js**） | MIT |
| `MIT-FluentSystemIcons.txt` | Fluent System Icons 图标字体 | MIT |
| `OFL-1.1-NotoSansSC.txt` | WJZ UI 矢量字体（Noto Sans SC 子集化改名） | SIL OFL 1.1 |
| `Unifont-OFL-1.1.txt` | GNU Unifont（内核 `font_cjk.bin` 与 GRUB `unicode.pf2`） | SIL OFL 1.1 |
| `Unifont-GPL2-exception.txt` | GNU Unifont 另一许可渠道 | GPL-2.0-or-later + GNU 字体嵌入例外 |

## 二、CPython 内建第三方库（2026-12-29 核对并补齐全文）

来源：`build-test/pyassets/python` 静态二进制（musl static-pie，无 `.symtab`）的版本串 / 错误串 / 符号字符串核对；详见 `worklines/licenses/REPORT.md` 与仓库根目录 `THIRD-PARTY-NOTICES.md` §2。

| 文件 | 覆盖组件 | 版本 | 许可证 |
|---|---|---|---|
| `zlib-LICENSE.txt` | zlib（deflate/inflate，zlib/gzip/zipfile） | 1.2.11 | zlib License |
| `expat-LICENSE.txt` | expat（XML 解析，pyexpat/_elementtree） | 2.11.0 | MIT |
| `bzip2-LICENSE.txt` | bzip2（_bz2） | 1.0.8 | bzip2 原版许可（BSD 风格） |
| `liblzma-LICENSE.txt` | XZ Utils liblzma（_lzma） | 5.2.5（置信度中） | Public Domain（备选 LGPL-2.1-or-later，见 `LGPL-2.1.txt`） |
| `sqlite3-LICENSE.txt` | SQLite（sqlite3 模块） | 3.37.2 | Public Domain |
| `libffi-LICENSE.txt` | libffi（_ctypes） | 版本未知 | MIT |
| `zstd-LICENSE.txt` | Zstandard（_zstd，归属待复核） | 1.4.8 | BSD-3-Clause |

未内建（无需附许可证）：OpenSSL、mpdecimal。

## 三、其他

- `README.md`：本说明文件。
- `THIRD-PARTY-NOTICES.md`（位于仓库根目录，随发行包分发）：第三方组件与许可总清单。
- libchewing 词库数据（`WJZKernel/chewing_data/` 下 5 个数据文件）与源码同按 LGPL-2.1-or-later 分发，复用 `LGPL-2.1.txt`。
- GRUB 启动菜单字体 `unicode.pf2` 派生自 GNU Unifont，许可复用 `Unifont-OFL-1.1.txt` / `Unifont-GPL2-exception.txt`。
- `icos/` 目录 99 个 `.ico` 为开发期素材，未进入 ISO/initrd 或任何发行二进制，不随包分发。