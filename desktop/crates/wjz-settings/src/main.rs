#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]
//! wjz-settings — WJZOS 设置
//!
//! 仿 ClassIsland 设置界面的「信息架构」与观感（左侧分组导航 + 右侧
//! SettingsExpander 式卡片：图标 / 标题 / 说明 / 右侧控件），但代码全部
//! 是自己用 Iced 写的 —— ClassIsland 是 GPL-3.0，这里只参考了版式，
//! 没有复制它的任何 XAML / C# 代码。
//!
//! 取值保存在同目录下的 wjz-settings.json，改一下就落盘。

mod model;
mod theme;
mod view;

use std::path::PathBuf;

use iced::window;
use iced::{Element, Font, Task, Theme};

use model::{Page, Values};

/// 窗口消息
#[derive(Debug, Clone)]
pub enum Message {
    SelectPage(Page),
    Toggle(&'static str, bool),
    Slide(&'static str, f32),
    Choice(&'static str, usize),
    Accent(usize),
    Click(&'static str),
}

pub struct App {
    values: Values,
    /// 临时状态提示（点按钮之类）
    status: String,
}

impl Default for App {
    fn default() -> Self {
        App {
            values: App::load(),
            status: String::new(),
        }
    }
}

impl App {
    fn config_path() -> PathBuf {
        let mut p = std::env::current_exe().unwrap_or_else(|_| PathBuf::from("."));
        p.pop();
        p.push("wjz-settings.json");
        p
    }

    fn load() -> Values {
        match std::fs::read_to_string(Self::config_path()) {
            Ok(s) => serde_json::from_str::<Values>(&s).unwrap_or_default(),
            Err(_) => Values::default(),
        }
    }

    fn save(&self) {
        if let Ok(s) = serde_json::to_string_pretty(&self.values) {
            let _ = std::fs::write(Self::config_path(), s);
        }
    }

    /// 深色 = 显式选了深色（"跟随系统" 在没有系统服务前按浅色处理）
    pub fn dark(&self) -> bool {
        self.values.c("theme_mode") == 1
    }

    pub fn radius(&self) -> f32 {
        self.values.f("radius")
    }

    pub fn status(&self) -> &str {
        &self.status
    }

    pub fn page(&self) -> Page {
        self.values.page
    }

    pub fn values(&self) -> &Values {
        &self.values
    }
}

fn update(state: &mut App, message: Message) -> Task<Message> {
    match message {
        Message::SelectPage(p) => state.values.page = p,
        Message::Toggle(key, v) => state.values.set_b(key, v),
        Message::Slide(key, v) => state.values.set_f(key, v),
        Message::Choice(key, idx) => state.values.set_c(key, idx),
        Message::Accent(i) => state.values.accent = i,
        Message::Click(label) => {
            state.status = format!("「{}」还没有接后端（我先把界面做出来）", label);
        }
    }
    state.save();
    Task::none()
}

fn view(state: &App) -> Element<'_, Message> {
    view::view(state.values(), state.page(), state.radius(), state.status())
}

fn app_theme(state: &App) -> Theme {
    theme::theme(state.dark(), state.values.accent)
}

/// 候选中文字体：(文件路径, 字体族名)。
///
/// Iced 只认识「你自己加载进去」的字体，光写字体名不会去找系统字体；
/// 不加载的话中文全是豆腐块。这里按顺序找第一个能读到的：
/// 先看程序旁边的 assets/fonts（方便打包/移植），再找系统字体。
const FONT_REGULAR: &[(&str, &str)] = &[
    ("assets/fonts/wjz-ui.ttf", "WJZ UI"),
    ("assets/fonts/SourceHanSansSC-Regular.otf", "Source Han Sans SC"),
    (r"C:\Windows\Fonts\msyh.ttc", "Microsoft YaHei"),
    (r"C:\Windows\Fonts\simhei.ttf", "SimHei"),
    (r"C:\Windows\Fonts\simsun.ttc", "SimSun"),
    ("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", "Noto Sans CJK SC"),
    ("/usr/share/fonts/truetype/wqy/wqy-microhei.ttc", "WenQuanYi Micro Hei"),
];

/// 粗体单独加载：msyh.ttc 里只有常规字重，请求 Medium/SemiBold 时
/// 匹配不到字形会回退到内置 Roboto，中文就变成豆腐块了。
const FONT_BOLD: &[&str] = &[
    "assets/fonts/wjz-ui-bold.ttf",
    r"C:\Windows\Fonts\msyhbd.ttc",
    r"C:\Windows\Fonts\simhei.ttf",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
];

fn read_first(paths: &[&str]) -> Option<Vec<u8>> {
    for p in paths {
        if let Ok(bytes) = std::fs::read(p) {
            if bytes.len() > 1024 {
                return Some(bytes);
            }
        }
    }
    None
}

fn load_cjk_font() -> Option<(Vec<u8>, &'static str)> {
    for (path, family) in FONT_REGULAR {
        if let Ok(bytes) = std::fs::read(path) {
            if bytes.len() > 1024 {
                return Some((bytes, family));
            }
        }
    }
    None
}

fn main() -> iced::Result {
    let mut app = iced::application("设置 — WJZOS", update, view)
        .theme(app_theme)
        .window(window::Settings {
            size: iced::Size::new(1120.0, 740.0),
            min_size: Some(iced::Size::new(780.0, 520.0)),
            ..Default::default()
        });

    let family: &'static str = match load_cjk_font() {
        Some((bytes, family)) => {
            app = app.font(bytes);
            family
        }
        None => "Microsoft YaHei UI",
    };
    let _ = theme::UI_FAMILY.set(family);

    // 粗体（卡片标题、页标题要用），有就加载，没有就算了
    if let Some(bold) = read_first(FONT_BOLD) {
        app = app.font(bold);
    }

    app.default_font(Font::with_name(family)).run()
}
