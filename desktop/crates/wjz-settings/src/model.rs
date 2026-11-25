//! 数据：导航、页面、卡片、控件。
//!
//! 版式照 Fluent 的 NavigationView + SettingsExpander，但这一份里的每一条
//! 都是 WJZOS 自己的设置：帧缓冲分辨率、终端、/mnt、pkg、UHCI 输入设备……
//! 文案不来自任何别的项目。

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Page {
    General,
    Display,
    Appearance,
    Terminal,
    Window,
    Network,
    Storage,
    Packages,
    Input,
    About,
}

pub struct NavEntry {
    pub page: Page,
    pub label: &'static str,
    /// Segoe Fluent Icons 字形
    pub icon: &'static str,
    pub gap_before: bool,
}

pub const NAV: &[NavEntry] = &[
    NavEntry { page: Page::General,    label: "基本",   icon: "\u{e713}", gap_before: false },
    NavEntry { page: Page::Display,    label: "显示",   icon: "\u{e7f8}", gap_before: false },
    NavEntry { page: Page::Appearance, label: "外观",   icon: "\u{e51e}", gap_before: false },
    NavEntry { page: Page::Terminal,   label: "终端",   icon: "\u{e5c1}", gap_before: false },
    NavEntry { page: Page::Window,     label: "窗口",   icon: "\u{f485}", gap_before: false },
    NavEntry { page: Page::Network,    label: "网络",   icon: "\u{e71b}", gap_before: false },
    NavEntry { page: Page::Storage,    label: "存储",   icon: "\u{e6b7}", gap_before: false },
    NavEntry { page: Page::Packages,   label: "软件包", icon: "\u{e071}", gap_before: false },
    NavEntry { page: Page::Input,      label: "输入设备", icon: "\u{e710}", gap_before: false },
    NavEntry { page: Page::About,      label: "关于 WJZOS", icon: "\u{e9e4}", gap_before: true },
];

pub const PAGE_ORDER: &[Page] = &[
    Page::General, Page::Display, Page::Appearance, Page::Terminal, Page::Window,
    Page::Network, Page::Storage, Page::Packages, Page::Input, Page::About,
];

impl Page {
    pub fn title(self) -> &'static str {
        match self {
            Page::General => "基本",
            Page::Display => "显示",
            Page::Appearance => "外观",
            Page::Terminal => "终端",
            Page::Window => "窗口",
            Page::Network => "网络",
            Page::Storage => "存储",
            Page::Packages => "软件包",
            Page::Input => "输入设备",
            Page::About => "关于 WJZOS",
        }
    }

    pub fn index(self) -> usize {
        PAGE_ORDER.iter().position(|p| *p == self).unwrap_or(0)
    }

    pub fn from_index(i: usize) -> Page {
        *PAGE_ORDER.get(i).unwrap_or(&Page::General)
    }
}

pub enum Ctl {
    Switch(&'static str),
    Combo {
        key: &'static str,
        opts: &'static [&'static str],
        width: f32,
    },
    Slider {
        key: &'static str,
        min: f32,
        max: f32,
        unit: &'static str,
    },
    Accent,
    Value(&'static str),
}

pub struct Card {
    pub icon: &'static str,
    pub header: &'static str,
    pub desc: &'static str,
    pub ctl: Ctl,
}

pub struct Section {
    pub title: &'static str,
    pub icon: &'static str,
    pub cards: Vec<Card>,
}

fn c(icon: &'static str, header: &'static str, desc: &'static str, ctl: Ctl) -> Card {
    Card { icon, header, desc, ctl }
}

pub fn sections(page: Page) -> Vec<Section> {
    match page {
        Page::General => vec![
            Section {
                title: "启动",
                icon: "\u{e342}",
                cards: vec![
                    c("\u{eea1}", "启动后进入", "系统初始化完成后直接进入的环境。命令行最省内存，桌面上才有窗口。", Ctl::Combo { key: "start_mode", opts: &["桌面", "命令行", "上次会话"], width: 120.0 }),
                    c("\u{e7c3}", "显示内核日志", "把内核初始化的每一行都打在屏幕上，排查启动问题时打开。", Ctl::Switch("boot_log")),
                    c("\u{e8ab}", "开机自检", "启动时检查内存、virtio 磁盘和 USB 控制器，关掉大约能省 0.3 秒。", Ctl::Switch("selftest")),
                    c("\u{e7b3}", "出错时的处理", "内核 panic 或严重错误之后的动作。", Ctl::Combo { key: "crash_mode", opts: &["停在错误屏", "自动重启", "关机"], width: 135.0 }),
                ],
            },
            Section {
                title: "会话",
                icon: "\u{e8a9}",
                cards: vec![
                    c("\u{e6b7}", "自动挂载 /mnt", "启动时把 ext2 磁盘挂到 /mnt，程序和数据都放在这里。", Ctl::Switch("auto_mount")),
                    c("\u{f485}", "恢复上次的窗口", "重新进入桌面时，把上次开着的终端和浏览器窗口再开一遍。", Ctl::Switch("restore_windows")),
                    c("\u{e5c1}", "默认输入法", "装载哪一种输入方式。拼音靠 Ctrl+Space 切换中英文。", Ctl::Combo { key: "ime", opts: &["英文直输", "拼音（Ctrl+Space）"], width: 168.0 }),
                ],
            },
        ],
        Page::Display => vec![
            Section {
                title: "屏幕",
                icon: "\u{e7f8}",
                cards: vec![
                    c("\u{e7f8}", "分辨率", "帧缓冲的尺寸。切成显卡不支持的尺寸会自动退回 1024 × 768。", Ctl::Combo { key: "resolution", opts: &["1024 × 768", "1280 × 720", "800 × 600"], width: 135.0 }),
                    c("\u{e790}", "颜色深度", "每个像素占多少位。16 位省一点显存，但渐变会有断层。", Ctl::Combo { key: "bpp", opts: &["32 位（真彩）", "24 位", "16 位（高彩）"], width: 150.0 }),
                    c("\u{e7c4}", "界面缩放", "整体放大界面元素，小屏幕上更好点。", Ctl::Slider { key: "ui_scale", min: 0.75, max: 1.5, unit: "×" }),
                    c("\u{e916}", "光标大小", "鼠标指针的边长，触控板上小一点更精确。", Ctl::Slider { key: "cursor_size", min: 8.0, max: 24.0, unit: "像素" }),
                ],
            },
            Section {
                title: "效果",
                icon: "\u{edc1}",
                cards: vec![
                    c("\u{edc1}", "界面动画", "窗口打开、页面切换时的过渡动画。", Ctl::Switch("anim")),
                    c("\u{e5e3}", "减弱动效", "去掉闪烁和快速位移，长时间盯着屏幕时舒服一些。", Ctl::Switch("reduce_motion")),
                ],
            },
        ],
        Page::Appearance => vec![
            Section {
                title: "主题",
                icon: "\u{e5cb}",
                cards: vec![
                    c("\u{e5cb}", "颜色模式", "窗口和卡片的明暗。跟随系统时按壁纸亮度决定。", Ctl::Combo { key: "theme", opts: &["跟随系统", "明亮", "暗色"], width: 135.0 }),
                    c("\u{e790}", "强调色", "按钮、开关、选中项和导航强调条使用的颜色。", Ctl::Accent),
                    c("\u{eba8}", "圆角半径", "卡片、按钮和下拉菜单的圆角大小。", Ctl::Slider { key: "radius", min: 0.0, max: 16.0, unit: "像素" }),
                ],
            },
            Section {
                title: "桌面",
                icon: "\u{efbf}",
                cards: vec![
                    c("\u{e70f}", "背景不透明度", "桌面底色的不透明程度，0 就是纯色。", Ctl::Slider { key: "bg_alpha", min: 0.0, max: 1.0, unit: "" }),
                ],
            },
        ],
        Page::Terminal => vec![
            Section {
                title: "文字",
                icon: "\u{e5c1}",
                cards: vec![
                    c("\u{e7f4}", "字号", "终端字符的高度。", Ctl::Slider { key: "font_size", min: 10.0, max: 24.0, unit: "像素" }),
                    c("\u{e7c4}", "行高", "行与行之间的垂直距离，按字号倍数算。", Ctl::Slider { key: "line_height", min: 1.0, max: 2.0, unit: "×" }),
                    c("\u{e823}", "字体", "终端字符用的字体。等宽字体才能把表格对齐。", Ctl::Combo { key: "term_font", opts: &["WJZ 等宽", "系统等宽", "宋体点阵"], width: 135.0 }),
                ],
            },
            Section {
                title: "行为",
                icon: "\u{e8f1}",
                cards: vec![
                    c("\u{f465}", "配色方案", "前景、背景和 ANSI 十六色的整套配色。", Ctl::Combo { key: "term_scheme", opts: &["WJZ 暗色", "明亮", "高对比", "琥珀"], width: 135.0 }),
                    c("\u{e5c1}", "光标样式", "光标在字符位置上的形状。", Ctl::Combo { key: "cursor_style", opts: &["方块", "竖线", "下划线"], width: 120.0 }),
                    c("\u{e916}", "光标闪烁", "不闪烁时更稳，截图不会有半格。", Ctl::Switch("cursor_blink")),
                    c("\u{e7c4}", "Tab 宽度", "制表符显示成几个空格。", Ctl::Combo { key: "tab_width", opts: &["2 空格", "4 空格", "8 空格"], width: 120.0 }),
                ],
            },
            Section {
                title: "历史",
                icon: "\u{e8b7}",
                cards: vec![
                    c("\u{e74d}", "命令历史条数", "上下方向键能翻回多少条命令。", Ctl::Slider { key: "hist", min: 100.0, max: 2000.0, unit: "条" }),
                    c("\u{e71b}", "滚动缓冲", "往上滚多远还能看到输出。吃的是内存。", Ctl::Slider { key: "scrollback", min: 200.0, max: 2000.0, unit: "行" }),
                ],
            },
        ],
        Page::Window => vec![Section {
            title: "窗口",
            icon: "\u{f485}",
            cards: vec![
                c("\u{e7f4}", "窗口样式", "标题栏和边框的画法。", Ctl::Combo { key: "win_style", opts: &["直角", "圆角", "无边框"], width: 120.0 }),
                c("\u{e840}", "窗口置顶", "让当前窗口始终压在别的窗口上面。", Ctl::Switch("topmost")),
                c("\u{e740}", "平铺吸附", "拖到屏幕边缘时自动贴边、分屏。", Ctl::Switch("snap")),
                c("\u{e7c4}", "双击标题栏", "双击标题栏时的动作。", Ctl::Combo { key: "dblclick", opts: &["最大化", "最小化", "关闭", "无动作"], width: 120.0 }),
            ],
        }],
        Page::Network => vec![
            Section {
                title: "接口",
                icon: "\u{e71b}",
                cards: vec![
                    c("\u{e710}", "网卡", "QEMU / UTM 默认给的虚拟网卡。", Ctl::Value("e1000 · 已连接")),
                    c("\u{e768}", "自动获取地址", "用 DHCP 拿 IP；关掉后用下面填的静态地址。", Ctl::Switch("dhcp")),
                    c("\u{e711}", "静态地址", "关掉 DHCP 之后用的地址。", Ctl::Value("10.0.2.15 / 24")),
                    c("\u{e8a1}", "DNS", "域名解析服务器。", Ctl::Combo { key: "dns", opts: &["自动（跟随 DHCP）", "1.1.1.1", "223.5.5.5", "114.114.114.114"], width: 168.0 }),
                ],
            },
            Section {
                title: "代理",
                icon: "\u{eab0}",
                cards: vec![
                    c("\u{eab0}", "HTTP 代理", "留空表示不使用。只影响浏览器和 pkg 下载。", Ctl::Value("未设置")),
                ],
            },
        ],
        Page::Storage => vec![
            Section {
                title: "磁盘",
                icon: "\u{e6b7}",
                cards: vec![
                    c("\u{e6b7}", "块设备", "启动时由 virtio-blk 驱动挂上来的磁盘。", Ctl::Value("virtio-blk · 8192 KB")),
                    c("\u{e74d}", "文件系统", "/mnt 挂载的 ext2 卷，可读可写。", Ctl::Value("ext2")),
                    c("\u{e8b7}", "挂载点", "程序和用户数据的位置。", Ctl::Value("/mnt")),
                ],
            },
            Section {
                title: "维护",
                icon: "\u{e74d}",
                cards: vec![
                    c("\u{e7b8}", "应用目录", "pkg 装进来的 ELF 都在这里。", Ctl::Value("/mnt/apps")),
                    c("\u{e74d}", "临时目录", "内核和应用写临时文件的地方。", Ctl::Value("/tmp")),
                ],
            },
        ],
        Page::Packages => vec![
            Section {
                title: "仓库",
                icon: "\u{e071}",
                cards: vec![
                    c("\u{e8fd}", "软件源", "包索引从哪读。内置索引随 initrd 一起发布。", Ctl::Combo { key: "repo", opts: &["内置索引", "本地目录", "网络镜像"], width: 135.0 }),
                    c("\u{e8ab}", "安装前校验", "装之前逐字节比对大小，不通过就不写盘。", Ctl::Switch("verify")),
                    c("\u{e7b8}", "安装目录", "包里解出来的 ELF 落在哪。", Ctl::Value("/mnt/apps")),
                ],
            },
            Section {
                title: "操作",
                icon: "\u{e768}",
                cards: vec![
                    c("\u{e8fd}", "安装命令", "在终端里执行，不用点按钮。", Ctl::Value("pkg install <名字>")),
                    c("\u{e74d}", "卸载命令", "删掉装进来的文件并更新索引。", Ctl::Value("pkg remove <名字>")),
                ],
            },
        ],
        Page::Input => vec![
            Section {
                title: "键盘",
                icon: "\u{e342}",
                cards: vec![
                    c("\u{e823}", "键盘布局", "按哪个地区的键位解释扫描码。", Ctl::Combo { key: "layout", opts: &["US 101", "UK", "德语"], width: 120.0 }),
                    c("\u{e916}", "重复延迟", "按住不放多久开始连发。", Ctl::Combo { key: "repeat_delay", opts: &["短（250 ms）", "中（500 ms）", "长（750 ms）"], width: 150.0 }),
                    c("\u{e767}", "重复速率", "连发时每秒出多少个字符。", Ctl::Combo { key: "repeat_rate", opts: &["慢", "中", "快"], width: 100.0 }),
                ],
            },
            Section {
                title: "指针",
                icon: "\u{e5c1}",
                cards: vec![
                    c("\u{e7f4}", "指针速度", "相对鼠标的移动倍率。绝对坐标设备不受影响。", Ctl::Slider { key: "pointer_speed", min: 0.5, max: 2.0, unit: "×" }),
                    c("\u{e5c1}", "触控（绝对坐标）", "usb-tablet / 触控屏按 HID 报告描述符里的绝对坐标定位。关掉就只认相对鼠标。", Ctl::Switch("touch_abs")),
                ],
            },
        ],
        Page::About => vec![
            Section {
                title: "系统",
                icon: "\u{e9e4}",
                cards: vec![
                    c("\u{e946}", "版本", "当前安装的 WJZOS 版本。", Ctl::Value("WJZOS 0.1.3")),
                    c("\u{e71b}", "内核", "启动时加载的内核与引导协议。", Ctl::Value("WJZKernel · Multiboot2")),
                    c("\u{e6b7}", "内存", "启动时自检到的物理内存。", Ctl::Value("2048 MB")),
                    c("\u{e7f8}", "显示", "帧缓冲的尺寸和色深。", Ctl::Value("1024 × 768 · 32 bpp")),
                ],
            },
            Section {
                title: "项目",
                icon: "\u{e71b}",
                cards: vec![
                    c("\u{eab0}", "源码仓库", "项目地址。", Ctl::Value("github.com/The-WJZ/wjzos")),
                    c("\u{e895}", "许可", "本项目使用的开源许可。", Ctl::Value("MIT")),
                    c("\u{e9e4}", "设置配置文件", "改一项就写进去一次。", Ctl::Value(r"%APPDATA%\WJZOS\settings.json")),
                ],
            },
        ],
    }
}
