#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]
//! wjz-settings —— WJZOS 的设置中心（桌面端）。
//!
//! 界面语言照 Fluent 的 NavigationView + SettingsExpander：左侧导航 283、
//! 标题栏 48、内容区最宽 960、卡片「图标 + 标题 + 说明 + 右侧控件」。
//! 每一条设置都是 WJZOS 自己的（帧缓冲、终端、/mnt、pkg、UHCI 输入设备）。
//!
//! 取值写在 %APPDATA%\WJZOS\settings.json，改一项就落盘一次；
//! 内核目前还没读这个文件，所以「动作类」按钮只给提示，不改系统。

mod model;
mod theme;
mod view;

use std::collections::HashMap;
use std::path::PathBuf;
use std::sync::OnceLock;

use iced::window::{self, Position};
use iced::{Element, Font, Task};
use serde::{Deserialize, Serialize};

use model::Page;

/// 界面上用到的字体族名，加载后填进来
pub static UI_FAMILY: OnceLock<&'static str> = OnceLock::new();
pub static ICON_FAMILY: OnceLock<&'static str> = OnceLock::new();

pub fn ui_font() -> &'static str {
    UI_FAMILY.get().copied().unwrap_or("Microsoft YaHei UI")
}

pub fn icon_font() -> &'static str {
    ICON_FAMILY.get().copied().unwrap_or("Segoe MDL2 Assets")
}

#[derive(Debug, Clone)]
pub enum Message {
    Select(Page),
    Switch(&'static str),
    Choice(&'static str, usize),
    Slide(&'static str, f32),
    Accent(usize),
    Click(&'static str),
}

pub struct App {
    page: Page,
    accent: usize,
    vals: HashMap<String, f32>,
    toast: String,
}

/// 落盘格式：一项设置一个数（开关 0/1、下拉是序号、滑块是值）
#[derive(Serialize, Deserialize, Default)]
struct Saved {
    #[serde(default)]
    vals: HashMap<String, f32>,
    #[serde(default)]
    accent: usize,
    #[serde(default)]
    page: usize,
}

fn config_file() -> Option<PathBuf> {
    let base = std::env::var_os("APPDATA").or_else(|| std::env::var_os("XDG_CONFIG_HOME"))?;
    let mut dir = PathBuf::from(base);
    dir.push("WJZOS");
    let _ = std::fs::create_dir_all(&dir);
    dir.push("settings.json");
    Some(dir)
}

impl Default for App {
    fn default() -> Self {
        let mut vals: HashMap<String, f32> = HashMap::new();
        // 默认值：尽量和内核现在的行为一致（1024×768 真彩、自动挂载、绝对坐标触控开着）
        for (k, v) in [
            // 基本
            ("start_mode", 0.0), ("boot_log", 1.0), ("selftest", 1.0), ("crash_mode", 0.0),
            ("auto_mount", 1.0), ("restore_windows", 0.0), ("ime", 1.0),
            // 显示
            ("resolution", 0.0), ("bpp", 0.0), ("ui_scale", 1.0), ("cursor_size", 16.0),
            ("anim", 1.0), ("reduce_motion", 0.0),
            // 外观
            ("theme", 0.0), ("radius", 7.0), ("bg_alpha", 0.25),
            // 终端
            ("font_size", 14.0), ("line_height", 1.35), ("term_font", 0.0),
            ("term_scheme", 0.0), ("cursor_style", 0.0), ("cursor_blink", 1.0),
            ("tab_width", 1.0), ("hist", 500.0), ("scrollback", 600.0),
            // 窗口
            ("win_style", 0.0), ("topmost", 0.0), ("snap", 1.0), ("dblclick", 0.0),
            // 网络
            ("dhcp", 1.0), ("dns", 0.0),
            // 软件包
            ("repo", 0.0), ("verify", 1.0),
            // 输入设备
            ("layout", 0.0), ("repeat_delay", 1.0), ("repeat_rate", 1.0),
            ("pointer_speed", 1.0), ("touch_abs", 1.0),
        ] {
            vals.insert(k.to_string(), v);
        }

        // 截图 / 调试用的钩子
        if std::env::var("WJZ_THEME").map(|v| v == "dark").unwrap_or(false) {
            vals.insert("theme".into(), 2.0);
        }

        let saved = config_file()
            .and_then(|p| std::fs::read_to_string(p).ok())
            .and_then(|s| serde_json::from_str::<Saved>(&s).ok());

        let mut page = match std::env::var("WJZ_PAGE").unwrap_or_default().as_str() {
            "display" => Page::Display,
            "appearance" => Page::Appearance,
            "terminal" => Page::Terminal,
            "network" => Page::Network,
            "packages" => Page::Packages,
            "input" => Page::Input,
            "about" => Page::About,
            _ => Page::General,
        };
        let mut accent = 0usize;

        if let Some(s) = saved {
            for (k, v) in s.vals {
                if vals.contains_key(&k) {
                    vals.insert(k, v);
                }
            }
            accent = s.accent.min(theme::ACCENTS.len() - 1);
            if std::env::var("WJZ_PAGE").is_err() {
                page = Page::from_index(s.page);
            }
        }

        App { page, accent, vals, toast: String::new() }
    }
}

impl App {
    pub fn page(&self) -> Page {
        self.page
    }

    pub fn accent(&self) -> usize {
        self.accent
    }

    pub fn f(&self, key: &str) -> f32 {
        self.vals.get(key).copied().unwrap_or(0.0)
    }

    pub fn b(&self, key: &str) -> bool {
        self.f(key) > 0.5
    }

    pub fn c(&self, key: &str) -> usize {
        self.f(key).max(0.0) as usize
    }

    /// 主题：0 跟随系统（这里按明亮处理）、1 明亮、2 黑暗
    pub fn dark(&self) -> bool {
        self.c("theme") == 2
    }

    pub fn toast(&self) -> &str {
        &self.toast
    }
}

fn save(state: &App) {
    let Some(path) = config_file() else { return };
    let saved = Saved {
        vals: state.vals.clone(),
        accent: state.accent,
        page: state.page.index(),
    };
    if let Ok(text) = serde_json::to_string_pretty(&saved) {
        let _ = std::fs::write(path, text);
    }
}

fn update(state: &mut App, message: Message) -> Task<Message> {
    match message {
        Message::Select(p) => state.page = p,
        Message::Switch(key) => {
            let v = if state.b(key) { 0.0 } else { 1.0 };
            state.vals.insert(key.to_string(), v);
        }
        Message::Choice(key, idx) => {
            state.vals.insert(key.to_string(), idx as f32);
        }
        Message::Slide(key, v) => {
            state.vals.insert(key.to_string(), v);
        }
        Message::Accent(i) => state.accent = i,
        Message::Click(label) => {
            state.toast = format!("「{}」要在 WJZOS 里执行；桌面端只管界面和保存配置", label);
        }
    }
    save(state);
    Task::none()
}

fn view(state: &App) -> Element<'_, Message> {
    view::view(state)
}

fn app_theme(state: &App) -> iced::Theme {
    theme::iced_theme(state.dark())
}

/// 正文字体：编译期把随包的 OFL 字体（wjz-ui-*.ttf，自己子集化的 Noto Sans SC）
/// 嵌进 exe，运行时不再依赖 cwd 或 assets 目录。不再引用 HarmonyOS Sans —— 那是
/// 华为自有许可，改动和再分发都要单独授权。
const FONT_REGULAR_BYTES: &[u8] = include_bytes!("../assets/fonts/wjz-ui-regular.ttf");
const FONT_MEDIUM_BYTES: &[u8] = include_bytes!("../assets/fonts/wjz-ui-medium.ttf");
const UI_FAMILY_NAME: &str = "WJZ UI";

/// 图标字体：自带的 FluentSystemIcons（MIT）同样编进 exe，不再退回 Segoe。
const FONT_ICONS_BYTES: &[u8] = include_bytes!("../assets/fonts/FluentSystemIcons-Resizable.ttf");
const ICON_FAMILY_NAME: &str = "FluentSystemIcons-Resizable";

fn main() -> iced::Result {
    let mut app = iced::application("WJZ 设置", update, view)
        .theme(app_theme)
        .window(window::Settings {
            size: iced::Size::new(1000.0, 700.0),
            min_size: Some(iced::Size::new(780.0, 520.0)),
            position: Position::Centered,
            ..Default::default()
        });

    let _ = UI_FAMILY.set(UI_FAMILY_NAME);
    let _ = ICON_FAMILY.set(ICON_FAMILY_NAME);
    app = app
        .font(FONT_REGULAR_BYTES.to_vec())
        .font(FONT_MEDIUM_BYTES.to_vec())
        .font(FONT_ICONS_BYTES.to_vec());

    app.default_font(Font::with_name(ui_font())).run()
}
