# 第三方组件与许可

WJZOS 本体（内核、引导、终端）采用 MIT，见仓库根目录 `LICENSE`。
桌面设置程序 `desktop/crates/wjz-settings` 也是 MIT，但它随包分发两套第三方字体，
许可是各自独立的，必须一起发出去。

## 1. FluentSystemIcons（图标字体）

- 文件：`desktop/crates/wjz-settings/assets/fonts/FluentSystemIcons-Resizable.ttf`
- 用途：设置界面的导航 / 卡片图标
- 许可：**MIT**，Copyright (c) Microsoft Corporation
- 许可全文：`desktop/crates/wjz-settings/assets/fonts/MIT-FluentSystemIcons.txt`
- 来源：https://github.com/microsoft/fluentui-system-icons

## 2. WJZ UI（正文中文字体）

- 文件：`assets/fonts/wjz-ui-regular.ttf`、`assets/fonts/wjz-ui-medium.ttf`
- 来源：Noto Sans SC（Google / Adobe），取变量字体在 wght=400 / 500 上实例化，
  再按界面实际用到的字符集子集化、改名成 `WJZ UI`（每个字重约 340 KB）
- 许可：**SIL Open Font License 1.1**
- 许可全文：`desktop/crates/wjz-settings/assets/fonts/OFL-NotoSansSC.txt`
- 对 OFL 的遵守情况：
  - 保留版权声明与许可全文（即本目录下的 OFL 文件）
  - 未单独售卖字体
  - 已重命名，不再使用原字体名（OFL 的 Reserved Font Name 条款）

## 3. 未随包分发的字体

`main.rs` 里会按路径尝试加载 `C:\Windows\Fonts\msyh.ttc`、`simhei.ttf`、
`SegoeIcons.ttf` 作为兜底。这些是 Windows 自带字体，**不进安装包** ——
微软的字体许可不允许再分发。

## 4. Rust 依赖

依赖清单见 `Cargo.lock`，各 crate 的许可由 `cargo about` / `cargo deny` 可以导出。
随二进制分发时需要保留的许可文本，如果后续引入 GPL / LGPL 类依赖，要一并附上。
