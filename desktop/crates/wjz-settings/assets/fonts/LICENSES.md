# 字体与许可

这个目录只放**允许随包分发**的字体。系统字体（`msyh.ttc`、`simhei.ttf`、`SegoeIcons.ttf`）
只在运行时按绝对路径去读，不进安装包 —— 微软的字体许可不允许再分发。

## 现在随包的

| 文件 | 用途 | 体积 | 许可 |
| --- | --- | --- | --- |
| `FluentSystemIcons-Resizable.ttf` | 导航 / 卡片图标 | 1.4 MB | MIT（© Microsoft） |
| `wjz-ui-regular.ttf` | 正文（400） | 347 KB | OFL-1.1 |
| `wjz-ui-medium.ttf` | 标题 / 强调（500） | 347 KB | OFL-1.1 |

许可全文：`MIT-FluentSystemIcons.txt`、`OFL-NotoSansSC.txt`。

## 正文字体怎么来的

Noto Sans SC（`google/fonts` 里的变量字体 `NotoSansSC[wght].ttf`）→
按 wght=400 / 500 实例化 → 用界面和内核源码里出现过的字符做子集化 → 改名 `WJZ UI`。
脚本在 `C:\Users\18845\AppData\Local\Temp\make_wjz_font.py`，改文案后重新生成：

```bash
python -m fontTools.varLib.instancer NotoSansSC-VF.ttf wght=400 -o inst-400.ttf
python -m fontTools.subset inst-400.ttf --text-file=chars.txt \
  --layout-features='*' --name-IDs='*' --output-file=wjz-ui-regular.ttf
```

`chars.txt` 是源码里所有中文字符的并集（当前 1106 个字符 / 1531 个字形）。
以后如果界面加了新字，要么重跑一遍脚本，要么就让缺的字走系统雅黑兜底。

## 图标字体可以再瘦

1.4 MB 只用了 60 来个字形，正式发布前：

```bash
pyftsubset FluentSystemIcons-Resizable.ttf --unicodes="e02b,e06f,e071,e161,..." \
  --output-file=FluentSystemIcons-subset.ttf
```

记得同步改 `main.rs` 里的文件名。

## 明确不打包的

- **HarmonyOS Sans**：华为自有许可，改字形和再分发要单独授权。
- **msyh / simhei / Segoe Fluent Icons**：Windows 自带，禁止再分发。
- 终端等宽字体要自带的话，选 JetBrains Mono 或 Sarasa Mono SC（都 OFL）。
