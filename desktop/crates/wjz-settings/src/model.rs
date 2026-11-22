//! 设置项的数据模型：导航分组、每页的卡片、当前取值。
//!
//! 取值用「按名字存」的哈希表，而不是一堆具名字段：设置项会越来越多，
//! 这样加一项只改 `page()` 里的一行，不用动结构体和 update 的 match。
//! 序列化后就是一个普通的 JSON。

use std::collections::HashMap;

use serde::{Deserialize, Serialize};

/// 设置页（右侧内容区的一页）
#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub enum Page {
    Display,
    Sound,
    Power,
    Theme,
    Typography,
    Network,
    About,
}

impl Default for Page {
    fn default() -> Self {
        Page::Display
    }
}

/// 左侧导航的一项
pub struct NavItem {
    pub page: Page,
    pub label: &'static str,
    pub icon: &'static str,
}

/// 左侧导航的一个分组
pub struct NavGroup {
    pub title: &'static str,
    pub items: &'static [NavItem],
}

pub static NAV: &[NavGroup] = &[
    NavGroup {
        title: "系统",
        items: &[
            NavItem { page: Page::Display, label: "显示", icon: "屏" },
            NavItem { page: Page::Sound, label: "声音", icon: "音" },
            NavItem { page: Page::Power, label: "电源", icon: "电" },
        ],
    },
    NavGroup {
        title: "个性化",
        items: &[
            NavItem { page: Page::Theme, label: "主题与颜色", icon: "色" },
            NavItem { page: Page::Typography, label: "字体", icon: "字" },
        ],
    },
    NavGroup {
        title: "连接",
        items: &[
            NavItem { page: Page::Network, label: "网络", icon: "网" },
        ],
    },
    NavGroup {
        title: "其它",
        items: &[
            NavItem { page: Page::About, label: "关于本机", icon: "讯" },
        ],
    },
];

/// 右侧卡片里的控件
pub enum Ctl {
    /// 开关
    Toggle(&'static str),
    /// 滑块（带单位显示）
    Slider {
        key: &'static str,
        min: f32,
        max: f32,
        step: f32,
        unit: &'static str,
    },
    /// 下拉选择
    Choice {
        key: &'static str,
        options: &'static [&'static str],
    },
    /// 只读的值
    Value(&'static str),
    /// 右侧按钮
    Button(&'static str),
    /// 颜色选择（强调色）
    Accent,
}

/// 一张设置卡片
pub struct Card {
    pub icon: &'static str,
    pub title: &'static str,
    pub desc: &'static str,
    pub ctl: Ctl,
}

/// 一页 = 若干（可选分节标题 + 卡片）
pub struct Section {
    pub title: &'static str,
    pub cards: Vec<Card>,
}

/// 强调色预设（名字 + RGB）
pub static ACCENTS: &[(&str, (u8, u8, u8))] = &[
    ("蔚蓝", (0x00, 0x67, 0xC0)),
    ("青碧", (0x00, 0x8B, 0x8B)),
    ("翠绿", (0x00, 0x8A, 0x3C)),
    ("暖橙", (0xC4, 0x5A, 0x00)),
    ("玫红", (0xC2, 0x39, 0x5C)),
    ("紫罗兰", (0x6B, 0x4F, 0xC4)),
];

/// 持久化的取值
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Values {
    pub bools: HashMap<String, bool>,
    pub floats: HashMap<String, f32>,
    pub choices: HashMap<String, usize>,
    pub texts: HashMap<String, String>,
    pub page: Page,
    pub accent: usize,
}

impl Default for Values {
    fn default() -> Self {
        let mut v = Values {
            bools: HashMap::new(),
            floats: HashMap::new(),
            choices: HashMap::new(),
            texts: HashMap::new(),
            page: Page::Display,
            accent: 0,
        };
        // 默认值（第一次启动时）
        for (k, d) in [
            ("dark_mode", false),
            ("night_light", false),
            ("animations", true),
            ("muted", false),
            ("power_saving", false),
            ("wifi", true),
            ("bluetooth", false),
            ("auto_update", true),
        ] {
            v.bools.insert(k.into(), d);
        }
        for (k, d) in [
            ("brightness", 0.72),
            ("scale", 1.0),
            ("volume", 0.45),
            ("sleep_after", 15.0),
            ("font_size", 14.0),
            ("radius", 8.0),
        ] {
            v.floats.insert(k.into(), d);
        }
        for (k, d) in [
            ("resolution", 0usize),
            ("refresh", 0),
            ("alert_sound", 0),
            ("lock_after", 1),
            ("font_weight", 0),
            ("theme_mode", 0),
        ] {
            v.choices.insert(k.into(), d);
        }
        v.texts.insert("proxy".into(), String::new());
        v
    }
}

impl Values {
    pub fn b(&self, k: &str) -> bool {
        *self.bools.get(k).unwrap_or(&false)
    }
    pub fn f(&self, k: &str) -> f32 {
        *self.floats.get(k).unwrap_or(&0.0)
    }
    pub fn c(&self, k: &str) -> usize {
        *self.choices.get(k).unwrap_or(&0)
    }
    pub fn t(&self, k: &str) -> &str {
        self.texts.get(k).map(|s| s.as_str()).unwrap_or("")
    }

    pub fn set_b(&mut self, k: &str, v: bool) {
        self.bools.insert(k.into(), v);
    }
    pub fn set_f(&mut self, k: &str, v: f32) {
        self.floats.insert(k.into(), v);
    }
    pub fn set_c(&mut self, k: &str, v: usize) {
        self.choices.insert(k.into(), v);
    }
}

/// 每一页的卡片内容。
///
/// 这里刻意把文案写成「像真设置项」的样子：标题 + 一句说明 + 右侧控件，
/// 和 ClassIsland 那套 SettingsExpander 的信息层级一致（图标 / 标题 /
/// 描述 / 右侧控件），但布局和控件都是我们自己用 Iced 画的。
pub fn sections(page: Page) -> Vec<Section> {
    match page {
        Page::Display => vec![
            Section {
                title: "屏幕",
                cards: vec![
                    Card { icon: "亮", title: "亮度", desc: "调节屏幕背光强度。", ctl: Ctl::Slider { key: "brightness", min: 0.0, max: 1.0, step: 0.01, unit: "" } },
                    Card { icon: "夜", title: "夜间模式", desc: "降低蓝光，适合夜间使用。", ctl: Ctl::Toggle("night_light") },
                    Card { icon: "分", title: "分辨率", desc: "更改屏幕显示分辨率。", ctl: Ctl::Choice { key: "resolution", options: &["1024 × 768", "1280 × 720", "1440 × 900", "1920 × 1080"] } },
                    Card { icon: "缩", title: "显示缩放", desc: "放大界面元素，适合高分屏。", ctl: Ctl::Slider { key: "scale", min: 0.75, max: 2.0, step: 0.05, unit: "×" } },
                ],
            },
            Section {
                title: "外观",
                cards: vec![
                    Card { icon: "率", title: "刷新率", desc: "屏幕每秒重绘的次数。", ctl: Ctl::Choice { key: "refresh", options: &["60 Hz", "75 Hz", "90 Hz", "120 Hz"] } },
                    Card { icon: "动", title: "动画效果", desc: "关闭后界面切换不再有过渡动画。", ctl: Ctl::Toggle("animations") },
                ],
            },
        ],
        Page::Sound => vec![Section {
            title: "输出",
            cards: vec![
                Card { icon: "音", title: "音量", desc: "系统主音量。", ctl: Ctl::Slider { key: "volume", min: 0.0, max: 1.0, step: 0.01, unit: "" } },
                Card { icon: "静", title: "静音", desc: "临时关闭所有声音输出。", ctl: Ctl::Toggle("muted") },
                Card { icon: "铃", title: "提示音", desc: "通知和操作反馈的声音。", ctl: Ctl::Choice { key: "alert_sound", options: &["清脆", "柔和", "木质", "关闭"] } },
            ],
        }],
        Page::Power => vec![Section {
            title: "电源",
            cards: vec![
                Card { icon: "电", title: "省电模式", desc: "降低性能、限制后台任务以延长续航。", ctl: Ctl::Toggle("power_saving") },
                Card { icon: "眠", title: "自动休眠", desc: "无操作多久之后进入休眠。", ctl: Ctl::Slider { key: "sleep_after", min: 1.0, max: 60.0, step: 1.0, unit: " 分钟" } },
                Card { icon: "锁", title: "自动锁屏", desc: "休眠后是否需要密码解锁。", ctl: Ctl::Choice { key: "lock_after", options: &["不锁屏", "锁屏", "锁屏并断开网络"] } },
            ],
        }],
        Page::Theme => vec![
            Section {
                title: "外观",
                cards: vec![
                    Card { icon: "式", title: "颜色模式", desc: "浅色、深色，或跟随环境光。", ctl: Ctl::Choice { key: "theme_mode", options: &["浅色", "深色", "跟随系统"] } },
                    Card { icon: "色", title: "强调色", desc: "按钮、开关和选中项使用的颜色。", ctl: Ctl::Accent },
                    Card { icon: "圆", title: "圆角", desc: "卡片和控件的圆角大小。", ctl: Ctl::Slider { key: "radius", min: 0.0, max: 20.0, step: 1.0, unit: " px" } },
                ],
            },
            Section {
                title: "桌面",
                cards: vec![
                    Card { icon: "壁", title: "壁纸", desc: "更换桌面背景。", ctl: Ctl::Button("选择图片…") },
                    Card { icon: "分", title: "任务栏位置", desc: "底栏还是顶栏。", ctl: Ctl::Choice { key: "resolution", options: &["底部", "顶部", "左侧"] } },
                ],
            },
        ],
        Page::Typography => vec![Section {
            title: "字体",
            cards: vec![
                Card { icon: "字", title: "字号", desc: "界面文字的基准大小。", ctl: Ctl::Slider { key: "font_size", min: 10.0, max: 24.0, step: 1.0, unit: " px" } },
                Card { icon: "重", title: "字重", desc: "正文的笔画粗细。", ctl: Ctl::Choice { key: "font_weight", options: &["常规", "中等", "半粗"] } },
                Card { icon: "字", title: "当前字体", desc: "系统默认使用「思源黑体」，缺字时自动回退。", ctl: Ctl::Value("Source Han Sans SC") },
            ],
        }],
        Page::Network => vec![Section {
            title: "连接",
            cards: vec![
                Card { icon: "网", title: "Wi-Fi", desc: "无线网络开关。", ctl: Ctl::Toggle("wifi") },
                Card { icon: "蓝", title: "蓝牙", desc: "蓝牙开关。", ctl: Ctl::Toggle("bluetooth") },
                Card { icon: "连", title: "当前网络", desc: "已连接的网络名称。", ctl: Ctl::Value("wjzos-guest") },
                Card { icon: "代", title: "代理", desc: "HTTP 代理地址，留空表示不使用。", ctl: Ctl::Value("未设置") },
            ],
        }],
        Page::About => vec![Section {
            title: "设备",
            cards: vec![
                Card { icon: "版", title: "系统版本", desc: "WJZOS 0.1.3 (x86_64)", ctl: Ctl::Value("稳定版") },
                Card { icon: "核", title: "内核", desc: "WJZKernel 微内核", ctl: Ctl::Value("Multiboot2") },
                Card { icon: "分", title: "内存", desc: "已安装的物理内存", ctl: Ctl::Value("2046 MB") },
            ],
        }, Section {
            title: "更新",
            cards: vec![
                Card { icon: "更", title: "自动检查更新", desc: "有新版本时在通知中心提醒。", ctl: Ctl::Toggle("auto_update") },
                Card { icon: "检", title: "检查更新", desc: "立即检查是否有新版本。", ctl: Ctl::Button("检查") },
            ],
        }],
    }
}

/// 左侧导航里当前选中的页标题（内容区顶部用）
pub fn page_title(page: Page) -> (&'static str, &'static str) {
    match page {
        Page::Display => ("显示", "亮度、分辨率与缩放"),
        Page::Sound => ("声音", "输出音量、静音与提示音"),
        Page::Power => ("电源", "省电、休眠与锁屏"),
        Page::Theme => ("主题与颜色", "颜色模式、强调色与圆角"),
        Page::Typography => ("字体", "字号与字重"),
        Page::Network => ("网络", "Wi-Fi、蓝牙与代理"),
        Page::About => ("关于本机", "版本、内核与更新"),
    }
}
