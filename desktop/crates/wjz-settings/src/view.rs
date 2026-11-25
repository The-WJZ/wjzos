//! 界面拼装：标题栏 48 / 左侧导航 283 / 右侧内容（标题 + 卡片流，最宽 960）。

use std::path::PathBuf;

use iced::widget::text::Wrapping;
use iced::widget::overlay::menu;
use iced::widget::{button, column, container, image, pick_list, row, scrollable, slider, text, Space};
use iced::{Alignment, Border, Color, ContentFit, Element, Font, Length, Theme};

use crate::model::{self, Card, Ctl, Section};
use crate::theme::{pal, Pal, ACCENTS};
use crate::{icon_font, ui_font, App, Message};

const TITLEBAR_H: f32 = 48.0;
const PANE_W: f32 = 283.0;
const CONTENT_MAX: f32 = 960.0;

pub fn view(state: &App) -> Element<'static, Message> {
    let p = pal(state.dark());
    let body = row![nav(state, p), content(state, p)]
        .width(Length::Fill)
        .height(Length::Fill);

    container(column![title_bar(p), body].height(Length::Fill))
        .width(Length::Fill)
        .height(Length::Fill)
        .style(move |_t: &Theme| container::Style {
            background: Some(p.base.into()),
            ..Default::default()
        })
        .into()
}

/// 标题栏：AppLogo 18 + 「应用设置」12号 + 右侧版本号 / 更多
fn title_bar(p: Pal) -> Element<'static, Message> {
    let icon_el: Element<'static, Message> = match logo_path() {
        Some(path) => image(image::Handle::from_path(path))
            .width(18)
            .height(18)
            .content_fit(ContentFit::Contain)
            .into(),
        None => Space::with_width(Length::Fixed(18.0)).into(),
    };

    container(
        row![
            icon_el,
            Space::with_width(Length::Fixed(12.0)),
            text("WJZ 设置").size(12).style(move |_t: &Theme| text::Style {
                color: Some(p.text)
            }),
            Space::with_width(Length::Fill),
            text("0.1.3").size(12).style(move |_t: &Theme| text::Style {
                color: Some(p.sub)
            }),
            Space::with_width(Length::Fixed(12.0)),
            glyph_button("\u{ebac}", p),
        ]
        .align_y(Alignment::Center),
    )
    .padding([0, 16])
    .height(Length::Fixed(TITLEBAR_H))
    .width(Length::Fill)
    .into()
}

fn glyph_button(glyph: &'static str, p: Pal) -> Element<'static, Message> {
    button(icon(glyph, 16.0, p.sub))
        .width(Length::Fixed(32.0))
        .height(Length::Fixed(32.0))
        .padding(0)
        .on_press(Message::Click("更多选项"))
        .style(move |_t: &Theme, s| {
            let bg = matches!(s, button::Status::Hovered | button::Status::Pressed)
                .then(|| p.hover.into());
            button::Style {
                background: bg,
                text_color: p.text,
                border: Border {
                    color: Color::TRANSPARENT,
                    width: 0.0,
                    radius: 4.0.into(),
                },
                ..Default::default()
            }
        })
        .into()
}

fn logo_path() -> Option<PathBuf> {
    let mut dir = std::env::current_exe().ok()?;
    dir.pop();
    for rel in [r"E:\wjzos\desktop\crates\wjz-settings\assets\AppLogo.png", "assets/AppLogo.png", "AppLogo.png"] {
        let p = dir.join(rel);
        if p.exists() {
            return Some(p);
        }
    }
    None
}

/// 左侧导航（Fluent NavigationView 的观感：36 高、4 圆角、选中左强调条）
fn nav(state: &App, p: Pal) -> Element<'static, Message> {
    let mut col = column![].spacing(2).padding([8, 4]);

    for entry in model::NAV {
        if entry.gap_before {
            // 分隔线：只在中间画 1px，上下留白，不能把留白也涂成灰色
            col = col.push(
                container(
                    container(Space::with_height(Length::Fixed(1.0)))
                        .width(Length::Fill)
                        .style(move |_t: &Theme| container::Style {
                            background: Some(p.divider.into()),
                            ..Default::default()
                        }),
                )
                .width(Length::Fill)
                .padding([7, 10]),
            );
        }
        col = col.push(nav_item(entry, entry.page == state.page(), p));
    }

    container(scrollable(col).height(Length::Fill))
        .width(Length::Fixed(PANE_W))
        .height(Length::Fill)
        .style(move |_t: &Theme| container::Style {
            background: Some(p.pane.into()),
            ..Default::default()
        })
        .into()
}

fn nav_item(entry: &'static model::NavEntry, selected: bool, p: Pal) -> Element<'static, Message> {
    let bar = container(Space::with_width(Length::Fixed(3.0)))
        .height(Length::Fixed(16.0))
        .style(move |_t: &Theme| container::Style {
            background: selected.then(|| p.accent.into()),
            border: Border {
                color: Color::TRANSPARENT,
                width: 0.0,
                radius: 1.5.into(),
            },
            ..Default::default()
        });

    let body = row![
        bar,
        Space::with_width(Length::Fixed(9.0)),
        icon(entry.icon, 16.0, if selected { p.accent } else { p.text }),
        Space::with_width(Length::Fixed(12.0)),
        text(entry.label).size(14).style(move |_t: &Theme| text::Style {
            color: Some(p.text)
        }),
    ]
    .align_y(Alignment::Center)
    .height(Length::Fill);

    button(body)
        .width(Length::Fill)
        .height(Length::Fixed(36.0))
        .padding(0)
        .on_press(Message::Select(entry.page))
        .style(move |_t: &Theme, s| {
            let bg = if selected {
                Some(p.selected.into())
            } else if matches!(s, button::Status::Hovered | button::Status::Pressed) {
                Some(p.hover.into())
            } else {
                None
            };
            button::Style {
                background: bg,
                text_color: p.text,
                border: Border {
                    color: Color::TRANSPARENT,
                    width: 0.0,
                    radius: 4.0.into(),
                },
                ..Default::default()
            }
        })
        .into()
}

/// 右侧：页标题 + 卡片流
fn content(state: &App, p: Pal) -> Element<'static, Message> {
    let title = container(
        text(state.page().title())
            .size(28)
            .font(Font {
                family: iced::font::Family::Name(ui_font()),
                weight: iced::font::Weight::Medium,
                ..Default::default()
            })
            .style(move |_t: &Theme| text::Style { color: Some(p.text) }),
    )
    .padding([14, 28])
    .width(Length::Fill);

    let mut list = column![].spacing(4);
    for sec in model::sections(state.page()) {
        list = list.push(section(state, sec, p));
    }

    let scroller = scrollable(
        container(list)
            .padding([12, 12])
            .max_width(CONTENT_MAX)
            .width(Length::Fill),
    )
    .height(Length::Fill);

    let mut body = column![title, scroller].height(Length::Fill);

    if !state.toast().is_empty() {
        body = body.push(
            container(
                text(state.toast().to_string())
                    .size(12)
                    .style(move |_t: &Theme| text::Style { color: Some(p.sub) }),
            )
            .padding([6, 28]),
        );
    }

    container(body)
        .width(Length::Fill)
        .height(Length::Fill)
        .style(move |_t: &Theme| container::Style {
            background: Some(p.base.into()),
            ..Default::default()
        })
        .into()
}

fn section(state: &App, sec: Section, p: Pal) -> Element<'static, Message> {
    let mut cards = column![].spacing(4);
    for card in sec.cards {
        cards = cards.push(settings_card(state, card, p));
    }

    column![
        row![
            icon(sec.icon, 14.0, p.sub),
            Space::with_width(Length::Fixed(6.0)),
            text(sec.title)
                .size(13)
                .font(Font {
                    family: iced::font::Family::Name(ui_font()),
                    weight: iced::font::Weight::Medium,
                    ..Default::default()
                })
                .style(move |_t: &Theme| text::Style { color: Some(p.text) }),
        ]
        .align_y(Alignment::Center)
        .padding([0, 16]),
        cards,
    ]
    .spacing(6)
    .into()
}

/// 一张 SettingsExpander 卡片：图标 20 + 标题 14 / 说明 12 + 右侧控件
fn settings_card(state: &App, card: Card, p: Pal) -> Element<'static, Message> {
    let texts = column![
        text(card.header)
            .size(14)
            .font(Font {
                family: iced::font::Family::Name(ui_font()),
                weight: iced::font::Weight::Medium,
                ..Default::default()
            })
            .style(move |_t: &Theme| text::Style { color: Some(p.text) }),
        text(card.desc)
            .size(12)
            .wrapping(Wrapping::Word)
            .style(move |_t: &Theme| text::Style { color: Some(p.sub) }),
    ]
    .spacing(3)
    .width(Length::Fill);

    container(
        row![
            icon(card.icon, 20.0, p.sub),
            Space::with_width(Length::Fixed(16.0)),
            texts,
            Space::with_width(Length::Fixed(16.0)),
            control(state, card.ctl, p),
        ]
        .align_y(Alignment::Center),
    )
    .padding([16, 16])
    .width(Length::Fill)
    .style(move |_t: &Theme| container::Style {
        background: Some(p.card.into()),
        border: Border {
            color: p.stroke,
            width: 1.0,
            radius: 7.0.into(),
        },
        ..Default::default()
    })
    .into()
}

fn control(state: &App, ctl: Ctl, p: Pal) -> Element<'static, Message> {
    match ctl {
        Ctl::Switch(key) => switch(key, state.b(key), p),
        Ctl::Combo { key, opts, width } => {
            let idx = state.c(key).min(opts.len().saturating_sub(1));
            combo(key, opts, idx, width, p)
        }
        Ctl::Slider {
            key,
            min,
            max,
            unit,
        } => {
            let v = state.f(key);
            let shown = if unit == "像素" || unit == "分钟" {
                format!("{:.0} {}", v, unit)
            } else if unit.is_empty() {
                format!("{:.0}%", v * 100.0)
            } else if unit == "×" {
                format!("{:.2}{}", v, unit)
            } else {
                format!("{:.0}{}", v, unit)
            };
            row![
                slider(min..=max, v, move |x| Message::Slide(key, x))
                    .width(Length::Fixed(160.0)),
                Space::with_width(Length::Fixed(10.0)),
                container(text(shown).size(12).style(move |_t: &Theme| text::Style {
                    color: Some(p.sub)
                }))
                .width(Length::Fixed(64.0))
                .align_x(iced::alignment::Horizontal::Right),
            ]
            .align_y(Alignment::Center)
            .into()
        }
        Ctl::Accent => accent_row(state, p),
        Ctl::Value(s) => text(s)
            .size(13)
            .style(move |_t: &Theme| text::Style { color: Some(p.sub) })
            .into(),
    }
}

/// Fluent ToggleSwitch：40×20 轨道 + 12 圆点
fn switch(key: &'static str, on: bool, p: Pal) -> Element<'static, Message> {
    let track_bg = if on { p.accent } else { p.track_off };
    let knob = container(
        Space::with_width(Length::Fixed(12.0)).height(Length::Fixed(12.0)),
    )
    .style(move |_t: &Theme| container::Style {
        background: Some(if on { Color::WHITE } else { p.text }.into()),
        border: Border {
            color: Color::TRANSPARENT,
            width: 0.0,
            radius: 6.0.into(),
        },
        ..Default::default()
    });

    let inner: Element<'static, Message> = if on {
        row![
            Space::with_width(Length::Fill),
            knob,
            Space::with_width(Length::Fixed(4.0))
        ]
        .align_y(Alignment::Center)
        .into()
    } else {
        row![
            Space::with_width(Length::Fixed(4.0)),
            knob,
            Space::with_width(Length::Fill)
        ]
        .align_y(Alignment::Center)
        .into()
    };

    button(
        container(inner)
            .width(Length::Fixed(40.0))
            .height(Length::Fixed(20.0))
            .style(move |_t: &Theme| container::Style {
                background: Some(track_bg.into()),
                border: Border {
                    color: if on { Color::TRANSPARENT } else { p.ctrl_stroke },
                    width: if on { 0.0 } else { 1.0 },
                    radius: 10.0.into(),
                },
                ..Default::default()
            }),
    )
    .padding(0)
    .on_press(Message::Switch(key))
    .style(|_t: &Theme, _s| button::Style {
        background: None,
        text_color: Color::TRANSPARENT,
        border: Border {
            color: Color::TRANSPARENT,
            width: 0.0,
            radius: 10.0.into(),
        },
        ..Default::default()
    })
    .into()
}

/// ComboBox：用 Iced 的 pick_list（自带下拉菜单和箭头），再把外观换成 Fluent 的
fn combo(
    key: &'static str,
    opts: &'static [&'static str],
    idx: usize,
    width: f32,
    p: Pal,
) -> Element<'static, Message> {
    let options: Vec<&'static str> = opts.to_vec();
    let selected = options.get(idx).copied();

    pick_list(options, selected, move |choice| {
        Message::Choice(key, opts.iter().position(|o| *o == choice).unwrap_or(0))
    })
    .width(Length::Fixed(width))
    .text_size(13)
    .padding([6, 10])
    .style(move |_t: &Theme, _s: pick_list::Status| pick_list::Style {
        text_color: p.text,
        placeholder_color: p.sub,
        background: p.ctrl.into(),
        border: Border {
            color: p.ctrl_stroke,
            width: 1.0,
            radius: 4.0.into(),
        },
        handle_color: p.text,
    })
    .menu_style(move |_t: &Theme| menu::Style {
        background: Color::WHITE.into(),
        border: Border {
            color: p.ctrl_stroke,
            width: 1.0,
            radius: 7.0.into(),
        },
        text_color: p.text,
        selected_text_color: Color::WHITE,
        selected_background: p.accent.into(),
    })
    .into()
}

fn accent_row(state: &App, p: Pal) -> Element<'static, Message> {
    let mut r = row![].spacing(8).align_y(Alignment::Center);
    for (i, (_name, (cr, cg, cb))) in ACCENTS.iter().enumerate() {
        let color = Color::from_rgb8(*cr, *cg, *cb);
        let selected = state.accent() == i;
        r = r.push(
            button(Space::with_width(Length::Fixed(18.0)).height(Length::Fixed(18.0)))
                .width(Length::Fixed(26.0))
                .height(Length::Fixed(26.0))
                .padding(1)
                .on_press(Message::Accent(i))
                .style(move |_t: &Theme, _s| button::Style {
                    background: Some(color.into()),
                    text_color: Color::WHITE,
                    border: Border {
                        color: if selected { p.text } else { Color::TRANSPARENT },
                        width: if selected { 2.0 } else { 0.0 },
                        radius: 13.0.into(),
                    },
                    ..Default::default()
                }),
        );
    }
    r.into()
}

/// 图标：Segoe Fluent Icons 字形
fn icon(glyph: &'static str, size: f32, color: Color) -> Element<'static, Message> {
    text(glyph)
        .size(size)
        .font(Font::with_name(icon_font()))
        .style(move |_t: &Theme| text::Style { color: Some(color) })
        .into()
}









