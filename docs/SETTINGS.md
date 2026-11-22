# wjz-settings — WJZOS 设置（Rust + Iced）

仿 [ClassIsland](https://github.com/ClassIsland/ClassIsland) 设置界面的版式与观感做的一版设置应用。

> **授权说明**：ClassIsland 是 **GPL-3.0**。这里**只参考了信息架构和视觉风格**
> （左侧分组导航、右侧「图标 + 标题 + 说明 + 右侧控件」的卡片、分节标题、
> 圆角卡片），代码全部用 Iced 从零写，没有复制它的任何 XAML / C# 代码或资源。
> 本项目保持 MIT。可以对照 `docs/REFACTOR-PLAN.md` 的 D7 条。

## 长什么样

浅色（默认）：

![浅色](images/settings-light.png)

深色 + 紫罗兰强调色（"主题与颜色"页）：

![深色](images/settings-dark.png)

```
┌───────────────────┬──────────────────────────────────────────────┐
│ 设置              │  显示                                        │
│ WJZOS             │  亮度、分辨率与缩放                          │
│                   │                                              │
│ 系统              │  屏幕                                        │
│ ▏屏 显示          │  ┌────────────────────────────────────────┐  │
│  音 声音          │  │ 亮  亮度                         [——●——] 72%│
│  电 电源          │  └────────────────────────────────────────┘  │
│                   │  ┌────────────────────────────────────────┐  │
│ 个性化            │  │ 夜  夜间模式                     [ ●  ]  │  │
│  色 主题与颜色    │  └────────────────────────────────────────┘  │
│  字 字体          │  ┌────────────────────────────────────────┐  │
│                   │  │ 分  分辨率              [1024 × 768 ▾]  │  │
│ 连接              │  └────────────────────────────────────────┘  │
│  网 网络          │                                              │
│                   │  外观                                        │
│ 其它              │  …                                           │
│  讯 关于本机      │                                              │
│                   │                                              │
│ WJZOS 0.1.3       │                                              │
└───────────────────┴──────────────────────────────────────────────┘
```

- 左侧 248px 固定栏：分组标题（小字、次要色）+ 导航项；选中项有 **3px 强调色竖条** + 14% 强调色底
- 右侧：页标题（26px 半粗）+ 副标题 + 滚动区；每页按「分节」分组，卡片之间 4px 间距
- 卡片：圆角（可调，默认 8px）+ 1px 细边框 + 极淡投影，左侧图标、标题 14px、说明 12px 次要色，右侧控件右对齐
- 控件：开关（toggler）、滑块（右侧显示 72% / 1.00× / 15 分钟）、下拉（pick_list）、只读值、小按钮、强调色圆点

## 主题

配色是自定的 Fluent 风格两套：

| 角色 | 浅色 | 深色 |
|------|------|------|
| 窗口底 | `#F3F3F3` | `#1F1F1F` |
| 侧栏 | `#EBEBEB` | `#252525` |
| 卡片 | `#FFFFFF` | `#2C2C2C` |
| 细边框 | `#E2E2E2` | `#3A3A3A` |
| 次要文字 | `#636363` | `#A6A6A6` |

强调色 6 选 1（蔚蓝 / 青碧 / 翠绿 / 暖橙 / 玫红 / 紫罗兰），切换后按钮、开关、选中态一起变。

## 目录

```
Cargo.toml                          # workspace
desktop/crates/wjz-settings/
├── Cargo.toml
└── src/
    ├── main.rs                     # App / Message / update / 持久化
    ├── model.rs                    # 导航结构、每页卡片定义、取值
    ├── theme.rs                    # 调色板 + 卡片/侧栏/导航样式
    └── view.rs                     # 界面组装
```

取值存在 exe 同目录的 `wjz-settings.json`，改一下立即落盘。

## 构建 / 运行

```bash
# Windows (MSYS2, 本机验证用)
bash build-test/rustbuild.sh          # 出 release 版
# 产物在【仓库根】的 target/ 下（因为是 workspace），不是在 crate 目录里
./target/release/wjz-settings.exe     # 21.6 MB，启动几乎瞬时
# 对比：debug 版 target/debug/wjz-settings.exe 有 250 MB，启动要 20 秒

# Linux
cd desktop/crates/wjz-settings && cargo run --release
```

> 本机 crates.io 直连会卡在 "Updating crates.io index"，已在
> `E:\toolchain\cargo-home\config.toml` 配了清华 TUNA 的 sparse 镜像。

## 踩过的坑（都修了）

1. **中文全是豆腐块**
   Iced 只认「显式加载进来」的字体，`Font::with_name("微软雅黑")` 并不会去
   找系统字体。修法：启动时按候选列表 `std::fs::read` 一个中文字体，用
   `application(..).font(bytes)` 加载，再把 `default_font` 设成它的族名。
2. **只有标题是豆腐块，正文正常**
   `Font { weight: Medium, ..Font::DEFAULT }` 把字体族留成了 SansSerif（内置
   Roboto，无汉字），一改字重就整片回退。修法：`theme::font(weight)` 一律
   带上 `Family::Name(加载到的族名)`。
3. **Medium/SemiBold 仍然缺字**
   `msyh.ttc` 里只有常规字重，500/600 匹配不到。修法：额外加载 `msyhbd.ttc`，
   标题直接用 `Weight::Bold`（700）。
4. **配置读不进去**
   `Set-Content -Encoding utf8` 会带 BOM，`serde_json` 直接解析失败并静默
   回退默认值。写配置要用不带 BOM 的 UTF-8。

## 还没做的

- 界面是**独立进程的桌面程序**，还没接 `wjzhal` / `wjzipc`（所以点按钮只会提示"还没接后端"）
- 响应式断点（窄屏收起侧栏、手机宽度改单列）还没做
- 国际化、搜索框、插件设置页（ClassIsland 那套 `SettingsExpander` 的扩展机制）
- Iced 的 debug 版启动要 20 秒左右（wgpu 初始化 + 250MB 二进制），日常用 release 版
