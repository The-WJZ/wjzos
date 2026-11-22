//! 界面组装：左侧导航 + 右侧设置卡片。

use iced::widget::{
    button, column, container, pick_list, row, scrollable, slider, text, toggler, Space,
};
use iced::{Alignment, Border, Color, Element, Font, Length, Theme};

use crate::model::{self, Card, Ctl, Page, Section, Values, ACCENTS};
use crate::{theme, Message};

const SIDEBAR_W: f32 = 248.0;
const PAD_X: u16 = 32;

/// 整个窗口
pub fn view(
    values: &Values,
    page: Page,
    radius: f32,
    status: &str,
) -> Element<'static, Message> {
    let nav = sidebar(values, page);
    let body = content(values, page, radius, status);

    row![nav, body]
        .width(Length::Fill)
        .height(Length::Fill)
        .into()
}

/// 左侧导航
fn sidebar(values: &Values, page: Page) -> Element<'static, Message> {
    let mut col = column![].spacing(2).padding([22, 12]);

    col = col.push(
        container(
            column![
                text("设置").size(22).font(theme::font(iced::font::Weight::Bold)),
                text("WJZOS").size(11).style(theme::value_text),
            ]
            .spacing(0),
        )
        .padding([0, 10]),
    );

    for group in model::NAV {
        col = col.push(
            container(text(group.title).size(11).style(theme::value_text))
                .padding([10, 10]),
        );
        for item in group.items {
            col = col.push(nav_item(item, item.page == page));
        }
    }

    let footer = container(text("WJZOS 0.1.3").size(11).style(theme::value_text))
        .padding([10, 10]);

    container(
        column![
            scrollable(col).height(Length::Fill),
            Space::with_height(Length::Fixed(4.0)),
            footer,
        ]
        .height(Length::Fill),
    )
    .width(Length::Fixed(SIDEBAR_W))
    .height(Length::Fill)
    .style(theme::sidebar)
    .into()
}

/// 一个导航项：选中时左侧有 3px 强调色竖条 + 淡色底
fn nav_item(item: &'static model::NavItem, selected: bool) -> Element<'static, Message> {
    let bar = container(Space::with_width(Length::Fixed(3.0)))
        .height(Length::Fixed(16.0))
        .style(move |t: &Theme| container::Style {
            background: if selected { Some(t.palette().primary.into()) } else { None },
            border: Border {
                color: Color::TRANSPARENT,
                width: 0.0,
                radius: 2.0.into(),
            },
            ..Default::default()
        });

    let label = text(item.label).size(14).font(theme::font(if selected {
        iced::font::Weight::Bold
    } else {
        iced::font::Weight::Normal
    }));

    let row = row![
        Space::with_width(Length::Fixed(9.0)),
        text(item.icon).size(14).style(if selected {
            theme::heading
        } else {
            theme::value_text
        }),
        Space::with_width(Length::Fixed(10.0)),
        label,
    ]
    .align_y(Alignment::Center);

    let content = if selected {
        Element::from(row![bar, row])
    } else {
        Element::from(row)
    };

    button(content)
        .width(Length::Fill)
        .height(Length::Fixed(36.0))
        .padding(0)
        .on_press(Message::SelectPage(item.page))
        .style(move |t: &Theme, status| {
            let hover = if t.palette().background.r < 0.5 {
                Color::from_rgba(1.0, 1.0, 1.0, 0.06)
            } else {
                Color::from_rgba(0.0, 0.0, 0.0, 0.05)
            };
            let bg = if selected {
                Some(Color { a: 0.14, ..t.palette().primary }.into())
            } else if matches!(status, button::Status::Hovered | button::Status::Pressed) {
                Some(hover.into())
            } else {
                None
            };
            button::Style {
                background: bg,
                text_color: t.palette().text,
                border: Border {
                    color: Color::TRANSPARENT,
                    width: 0.0,
                    radius: 6.0.into(),
                },
                ..Default::default()
            }
        })
        .into()
}

/// 右侧内容区
fn content(values: &Values, page: Page, radius: f32, status: &str) -> Element<'static, Message> {
    let (title, desc) = model::page_title(page);

    let mut list = column![].spacing(18);
    for sec in model::sections(page) {
        list = list.push(section(values, sec, radius));
    }

    let head = column![
        text(title).size(26).font(theme::font(iced::font::Weight::Bold)),
        text(desc).size(13).style(theme::value_text),
    ]
    .spacing(4);

    let mut col = column![
        head,
        Space::with_height(Length::Fixed(6.0)),
        scrollable(list).height(Length::Fill),
    ]
    .spacing(12);

    if !status.is_empty() {
        col = col.push(
            container(text(status.to_string()).size(12).style(theme::value_text))
                .padding([8, 12])
                .width(Length::Fill)
                .style(move |t: &Theme| container::Style {
                    background: Some(Color { a: 0.10, ..t.palette().primary }.into()),
                    border: Border {
                        color: Color::TRANSPARENT,
                        width: 0.0,
                        radius: 6.0.into(),
                    },
                    ..Default::default()
                }),
        );
    }

    container(col)
    .padding([26, PAD_X])
    .width(Length::Fill)
    .height(Length::Fill)
    .style(theme::root)
    .into()
}

fn section(values: &Values, sec: Section, radius: f32) -> Element<'static, Message> {
    let mut cards = column![].spacing(4);
    for c in sec.cards {
        cards = cards.push(card(values, c, radius));
    }
    column![
        text(sec.title).size(13).font(theme::font(iced::font::Weight::Bold)),
        cards,
    ]
    .spacing(8)
    .into()
}

/// 一张卡片：图标 + 标题 + 说明 + 右侧控件
fn card(values: &Values, c: Card, radius: f32) -> Element<'static, Message> {
    let texts = column![
        text(c.title).size(14).font(theme::font(iced::font::Weight::Bold)),
        text(c.desc).size(12).style(theme::value_text),
    ]
    .spacing(2);

    let control = control(values, &c.ctl, radius);

    container(
        row![
            container(text(c.icon).size(16).style(theme::value_text))
                .width(Length::Fixed(22.0)),
            texts,
            Space::with_width(Length::Fill),
            control,
        ]
        .align_y(Alignment::Center)
        .spacing(12),
    )
    .padding([13, 16])
    .width(Length::Fill)
    .style(move |t: &Theme| theme::card(t, radius))
    .into()
}

/// 卡片右侧的控件
fn control(values: &Values, ctl: &Ctl, radius: f32) -> Element<'static, Message> {
    let _ = radius;
    match ctl {
        Ctl::Toggle(key) => {
            let key = *key;
            toggler(values.b(key))
                .on_toggle(move |v| Message::Toggle(key, v))
                .size(18.0)
                .into()
        }
        Ctl::Slider {
            key,
            min,
            max,
            step,
            unit,
        } => {
            let key = *key;
            let (min, max, step, unit) = (*min, *max, *step, *unit);
            let v = values.f(key);
            let shown = if unit == "×" {
                format!("{:.2}{}", v, unit)
            } else if unit.is_empty() {
                format!("{:.0}%", v * 100.0)
            } else if unit.contains("分钟") {
                format!("{:.0}{}", v, unit)
            } else {
                format!("{:.0}{}", v, unit)
            };
            let pct = ((v - min) / (max - min).max(0.001)).clamp(0.0, 1.0);
            let _ = pct;

            row![
                slider(min..=max, v, move |x| Message::Slide(key, x))
                    .step(step)
                    .width(Length::Fixed(170.0)),
                container(text(shown).size(12).style(theme::value_text))
                    .width(Length::Fixed(58.0))
                    .align_x(iced::alignment::Horizontal::Right),
            ]
            .align_y(Alignment::Center)
            .spacing(10)
            .into()
        }
        Ctl::Choice { key, options } => {
            let key = *key;
            let opts = *options;
            let idx = values.c(key).min(opts.len().saturating_sub(1));
            pick_list(&opts[..], Some(opts[idx]), move |s| {
                let idx = opts.iter().position(|o| *o == s).unwrap_or(0);
                Message::Choice(key, idx)
            })
            .width(Length::Fixed(184.0))
            .text_size(13)
            .into()
        }
        Ctl::Value(s) => text(*s).size(13).style(theme::value_text).into(),
        Ctl::Button(label) => {
            let label = *label;
            button(text(label).size(13))
                .padding([6, 14])
                .style(theme::subtle_button)
                .on_press(Message::Click(label))
                .into()
        }
        Ctl::Accent => {
            let mut r = row![].spacing(8).align_y(Alignment::Center);
            for (i, (name, (cr, cg, cb))) in ACCENTS.iter().enumerate() {
                let color = Color::from_rgb8(*cr, *cg, *cb);
                let selected = values.accent == i;
                r = r.push(
                    button(Space::with_width(Length::Fixed(18.0)).height(Length::Fixed(18.0)))
                        .width(Length::Fixed(26.0))
                        .height(Length::Fixed(26.0))
                        .padding(0)
                        .on_press(Message::Accent(i))
                        .style(move |t: &Theme, _s| button::Style {
                            background: Some(color.into()),
                            text_color: Color::WHITE,
                            border: Border {
                                color: if selected {
                                    t.palette().text
                                } else {
                                    Color::TRANSPARENT
                                },
                                width: 2.0,
                                radius: 999.0.into(),
                            },
                            ..Default::default()
                        }),
                );
                if selected {
                    r = r.push(text(*name).size(12).style(theme::value_text));
                }
            }
            r.into()
        }
    }
}
