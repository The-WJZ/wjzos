//! 配色与主题。取 Fluent (WinUI 3) 的语义色：
//! 浅色 CardBackgroundFillColorDefault = #B3FFFFFF，描边 #0F000000；
//! 深色卡片 #0DFFFFFF 叠在 #202020 的基底上，接近 #2C2C2C。

use iced::{Color, Theme};

#[derive(Clone, Copy)]
pub struct Pal {
    /// 窗口基底（ClassIsland 用 Mica，这里用纯色近似）
    pub base: Color,
    /// 导航栏底色
    pub pane: Color,
    /// 卡片底
    pub card: Color,
    /// 卡片描边
    pub stroke: Color,
    /// 主文字
    pub text: Color,
    /// 次级文字
    pub sub: Color,
    /// 强调色
    pub accent: Color,
    /// 导航项悬停底
    pub hover: Color,
    /// 导航项选中底
    pub selected: Color,
    /// 输入类控件底色
    pub ctrl: Color,
    /// 输入类控件描边
    pub ctrl_stroke: Color,
    /// 分隔线
    pub divider: Color,
    /// 开关关闭时的轨道
    pub track_off: Color,
}

pub fn pal(dark: bool) -> Pal {
    if dark {
        Pal {
            base: Color::from_rgb8(0x20, 0x20, 0x20),
            pane: Color::from_rgb8(0x20, 0x20, 0x20),
            card: Color::from_rgb8(0x2c, 0x2c, 0x2c),
            stroke: Color::from_rgba8(0xff, 0xff, 0xff, 0.08),
            text: Color::from_rgb8(0xff, 0xff, 0xff),
            sub: Color::from_rgba8(0xff, 0xff, 0xff, 0.62),
            accent: Color::from_rgb8(0x4c, 0xc2, 0xff),
            hover: Color::from_rgba8(0xff, 0xff, 0xff, 0.06),
            selected: Color::from_rgba8(0xff, 0xff, 0xff, 0.09),
            ctrl: Color::from_rgb8(0x2d, 0x2d, 0x2d),
            ctrl_stroke: Color::from_rgba8(0xff, 0xff, 0xff, 0.10),
            divider: Color::from_rgba8(0xff, 0xff, 0xff, 0.08),
            track_off: Color::from_rgb8(0x1a, 0x1a, 0x1a),
        }
    } else {
        Pal {
            base: Color::from_rgb8(0xf3, 0xf3, 0xf3),
            pane: Color::from_rgb8(0xf3, 0xf3, 0xf3),
            card: Color::from_rgba8(0xff, 0xff, 0xff, 0.70),
            stroke: Color::from_rgba8(0x00, 0x00, 0x00, 0.057),
            text: Color::from_rgb8(0x1a, 0x1a, 0x1a),
            sub: Color::from_rgba8(0x00, 0x00, 0x00, 0.62),
            accent: Color::from_rgb8(0x00, 0x78, 0xd4),
            hover: Color::from_rgba8(0x00, 0x00, 0x00, 0.037),
            selected: Color::from_rgba8(0x00, 0x00, 0x00, 0.06),
            ctrl: Color::from_rgba8(0xff, 0xff, 0xff, 0.70),
            ctrl_stroke: Color::from_rgba8(0x00, 0x00, 0x00, 0.057),
            divider: Color::from_rgba8(0x00, 0x00, 0x00, 0.057),
            track_off: Color::from_rgb8(0xff, 0xff, 0xff),
        }
    }
}

/// 给 Iced 的默认控件（滑块、下拉、滚动条）用的调色板
pub fn iced_theme(dark: bool) -> Theme {
    let p = pal(dark);
    Theme::custom(
        "ClassIsland Fluent".to_string(),
        iced::theme::Palette {
            background: p.base,
            text: p.text,
            primary: p.accent,
            success: Color::from_rgb8(0x0f, 0x7b, 0x0f),
            danger: Color::from_rgb8(0xc4, 0x2b, 0x1c),
        },
    )
}

/// 强调色备选（Fluent 主题色板 + ClassIsland 默认蓝）
pub const ACCENTS: &[(&str, (u8, u8, u8))] = &[
    ("蓝", (0x00, 0x78, 0xd4)),
    ("青", (0x00, 0x99, 0xbc)),
    ("绿", (0x10, 0x7c, 0x10)),
    ("草绿", (0x49, 0x82, 0x05)),
    ("橙", (0xca, 0x50, 0x10)),
    ("红", (0xc4, 0x2b, 0x1c)),
    ("粉", (0xc2, 0x39, 0xb3)),
    ("紫", (0x88, 0x61, 0xbf)),
];
