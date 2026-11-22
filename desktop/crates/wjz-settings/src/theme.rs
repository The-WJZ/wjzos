//! 视觉样式：配色、卡片/侧栏/导航的风格。
//!
//! 走的是 Fluent 那套观感（浅色/深色 + 强调色 + 圆角卡片 + 极细边框），
//! 但所有数值都是自己定的，没有照抄任何项目的样式资源。

use iced::widget::{button, container, text};
use iced::{Border, Color, Shadow, Theme, Vector};

use crate::model::ACCENTS;

/// 把两个颜色按 t 混合（0 = a，1 = b）
pub fn mix(a: Color, b: Color, t: f32) -> Color {
    let t = t.clamp(0.0, 1.0);
    Color::from_rgba(
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t,
    )
}

/// 当前强调色
pub fn accent(idx: usize) -> Color {
    let (_, (r, g, b)) = ACCENTS[idx.min(ACCENTS.len() - 1)];
    Color::from_rgb8(r, g, b)
}

/// 生成一个 Iced 主题（浅色 / 深色各一套底色）
pub fn theme(dark: bool, accent_idx: usize) -> Theme {
    let p = iced::theme::Palette {
        background: if dark {
            Color::from_rgb8(0x1F, 0x1F, 0x1F)
        } else {
            Color::from_rgb8(0xF3, 0xF3, 0xF3)
        },
        text: if dark {
            Color::from_rgb8(0xF2, 0xF2, 0xF2)
        } else {
            Color::from_rgb8(0x1A, 0x1A, 0x1A)
        },
        primary: accent(accent_idx),
        success: Color::from_rgb8(0x2E, 0x9E, 0x5B),
        danger: Color::from_rgb8(0xD1, 0x34, 0x38),
    };
    Theme::custom(if dark { "WJZ Dark".to_string() } else { "WJZ Light".to_string() }, p)
}

fn dark_of(t: &Theme) -> bool {
    // 深色主题的底色偏暗，用它来分支即可，不必再传一个 flag
    t.palette().background.r < 0.5
}

fn surface(t: &Theme) -> Color {
    if dark_of(t) {
        Color::from_rgb8(0x2C, 0x2C, 0x2C)
    } else {
        Color::from_rgb8(0xFF, 0xFF, 0xFF)
    }
}

fn hairline(t: &Theme) -> Color {
    if dark_of(t) {
        Color::from_rgb8(0x3A, 0x3A, 0x3A)
    } else {
        Color::from_rgb8(0xE2, 0xE2, 0xE2)
    }
}

pub fn muted(t: &Theme) -> Color {
    if dark_of(t) {
        Color::from_rgb8(0xA6, 0xA6, 0xA6)
    } else {
        Color::from_rgb8(0x63, 0x63, 0x63)
    }
}

pub fn subtle(t: &Theme) -> Color {
    if dark_of(t) {
        Color::from_rgb8(0x7C, 0x7C, 0x7C)
    } else {
        Color::from_rgb8(0x8A, 0x8A, 0x8A)
    }
}

/// 整个窗口的底
pub fn root(t: &Theme) -> container::Style {
    container::Style {
        background: Some(t.palette().background.into()),
        ..Default::default()
    }
}

/// 左侧导航栏
pub fn sidebar(t: &Theme) -> container::Style {
    let bg = if dark_of(t) {
        Color::from_rgb8(0x25, 0x25, 0x25)
    } else {
        Color::from_rgb8(0xEB, 0xEB, 0xEB)
    };
    container::Style {
        background: Some(bg.into()),
        border: Border {
            color: hairline(t),
            width: 1.0,
            radius: 0.0.into(),
        },
        ..Default::default()
    }
}

/// 设置卡片（圆角 + 细边框 + 很淡的投影）
pub fn card(t: &Theme, radius: f32) -> container::Style {
    container::Style {
        background: Some(surface(t).into()),
        border: Border {
            color: hairline(t),
            width: 1.0,
            radius: radius.into(),
        },
        shadow: Shadow {
            color: Color::from_rgba(0.0, 0.0, 0.0, if dark_of(t) { 0.35 } else { 0.06 }),
            offset: Vector::new(0.0, 1.0),
            blur_radius: 2.0,
        },
        ..Default::default()
    }
}

/// 只读的值（卡片右侧那种灰字）
pub fn value_text(t: &Theme) -> text::Style {
    text::Style {
        color: Some(muted(t)),
    }
}

/// 左侧导航项
pub fn nav_item(t: &Theme) -> impl Fn(&Theme, button::Status) -> button::Style {
    let selected_bg = Color {
        a: 0.16,
        ..t.palette().primary
    };
    let hover_bg = if dark_of(t) {
        Color::from_rgba(1.0, 1.0, 1.0, 0.06)
    } else {
        Color::from_rgba(0.0, 0.0, 0.0, 0.05)
    };
    move |t: &Theme, status| {
        let bg = match status {
            button::Status::Active => None,
            button::Status::Hovered => Some(hover_bg.into()),
            button::Status::Pressed => Some(hover_bg.into()),
            _ => None,
        };
        let fg = if dark_of(t) {
            Color::from_rgb8(0xEA, 0xEA, 0xEA)
        } else {
            Color::from_rgb8(0x22, 0x22, 0x22)
        };
        button::Style {
            background: bg,
            text_color: fg,
            border: Border {
                color: selected_bg,
                width: 0.0,
                radius: 6.0.into(),
            },
            ..Default::default()
        }
    }
}

/// 强调色小方块（选中时外面套一圈）
pub fn swatch(selected: bool) -> impl Fn(&Theme, button::Status) -> button::Style {
    move |t: &Theme, status| {
        let ring = if selected {
            mix(t.palette().primary, Color::WHITE, 0.25)
        } else {
            Color::TRANSPARENT
        };
        let _ = status;
        button::Style {
            background: None,
            text_color: t.palette().text,
            border: Border {
                color: ring,
                width: if selected { 2.0 } else { 0.0 },
                radius: 999.0.into(),
            },
            ..Default::default()
        }
    }
}

/// 普通小按钮（"检查"、"选择图片…"）
pub fn subtle_button(t: &Theme, status: button::Status) -> button::Style {
    let base = if dark_of(t) {
        Color::from_rgb8(0x39, 0x39, 0x39)
    } else {
        Color::from_rgb8(0xF0, 0xF0, 0xF0)
    };
    let bg = match status {
        button::Status::Hovered => mix(base, t.palette().primary, 0.18),
        button::Status::Pressed => mix(base, t.palette().primary, 0.3),
        _ => base,
    };
    button::Style {
        background: Some(bg.into()),
        text_color: t.palette().text,
        border: Border {
            color: hairline(t),
            width: 1.0,
            radius: 6.0.into(),
        },
        ..Default::default()
    }
}

/// 内容区的大标题
pub fn heading(t: &Theme) -> text::Style {
    text::Style {
        color: Some(t.palette().text),
    }
}

/// 运行期加载的中文字体族名（main() 里 set 一次）
pub static UI_FAMILY: std::sync::OnceLock<&'static str> = std::sync::OnceLock::new();

/// 取一个带字重的中文字体。
///
/// 关键点：`Font { weight, ..Font::DEFAULT }` 会把 family 留在 SansSerif，
/// 那条路走的是内置 Roboto，没有汉字 —— 字重一改就全是豆腐块。
/// 所以 family 必须显式指向我们加载进来的那套中文字体。
pub fn font(weight: iced::font::Weight) -> iced::Font {
    iced::Font {
        family: iced::font::Family::Name(
            UI_FAMILY.get().copied().unwrap_or("Microsoft YaHei UI"),
        ),
        weight,
        ..iced::Font::DEFAULT
    }
}