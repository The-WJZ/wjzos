//! apps —— WJZOS 图形应用层。
//!
//! 每个带 UI 的应用都住在自己的文件里，只通过 `crate::ui` / `crate::ffi` 和内核交互：
//!   · files.rs    文件
//!   · notes.rs    备忘录
//!   · calc.rs     计算器
//!   · store.rs    应用商店（图形界面）
//!
//! 桌面壳只负责应用注册、生命周期（前台/挂起/关闭）、窗口合成与输入分发。

pub mod calc;
pub mod files;
pub mod notes;
pub mod store;

/* ── 应用注册表 ───────────────────────────────────────────── */
pub(crate) const APP_NONE: i32 = -1;
pub(crate) const APP_FILES: i32 = 0;
pub(crate) const APP_NOTES: i32 = 1;
pub(crate) const APP_CALC: i32 = 2;
pub(crate) const APP_STORE: i32 = 3;
pub(crate) const APP_SET: i32 = 4;
pub(crate) const APP_TERM: i32 = 5;
pub(crate) const NAPPS: usize = 6;
pub(crate) const NDI: usize = 4;       /* 桌面右侧图标数：文件/备忘录/计算器/应用商店 */

#[derive(Clone, Copy)]
pub(crate) struct AppDef {
    pub(crate) name: &'static [u8],
    pub(crate) glyph: &'static [u8],
    pub(crate) gscale: i32,
    pub(crate) top: u32,
    pub(crate) bot: u32,
}

pub(crate) const APPS: [AppDef; NAPPS] = [
    AppDef { name: "文件\0".as_bytes(), glyph: "文\0".as_bytes(), gscale: 2, top: 0x66DAFF, bot: 0x1C6EE0 },
    AppDef { name: "备忘录\0".as_bytes(), glyph: "记\0".as_bytes(), gscale: 2, top: 0xFFE07A, bot: 0xEFA21C },
    AppDef { name: "计算器\0".as_bytes(), glyph: "计\0".as_bytes(), gscale: 2, top: 0xB9C2D6, bot: 0x4A546A },
    AppDef { name: "应用商店\0".as_bytes(), glyph: "店\0".as_bytes(), gscale: 2, top: 0x4FB0FF, bot: 0x0B63D6 },
    AppDef { name: "设置\0".as_bytes(), glyph: "设\0".as_bytes(), gscale: 2, top: 0xB7BECC, bot: 0x5F687B },
    AppDef { name: "终端\0".as_bytes(), glyph: ">_\0".as_bytes(), gscale: 2, top: 0x444C5A, bot: 0x0F1218 },
];

/* ── Dock / 桌面图标几何 ──────────────────────────────────── */
pub(crate) const SLOT: i32 = 66;
pub(crate) const TILE: i32 = 52;
pub(crate) const HOVER_TILE: i32 = 60;
pub(crate) const DOCK_PAD: i32 = 12;
pub(crate) const DOCK_H: i32 = 72;
pub(crate) const DOCK_SLOTS: i32 = 6;  /* 6 个应用（台前调度入口已停用） */
pub(crate) const DI_TILE: i32 = 56;

/* 应用分类：0..=2 为进程内原生应用（文件/备忘录/计算器），其余为全屏应用或终端。 */