//! desktop.rs —— WJZOS 图形桌面（Rust 重写，macOS 风格）
//!
//! 布局参考 macOS Big Sur / Sonoma：
//!   · 顶部半透明菜单栏：左侧品牌小图标 + WJZOS / 文件 / 显示 / 帮助，右侧 Wi-Fi + 日期时间
//!   · 壁纸：暮色天空渐变 + 太阳光晕 + 星点 + 湖面反光 + 三层山峦剪影（全部整数运算，可局部重绘）
//!   · 桌面右侧竖排三个应用图标（应用商店 / 设置 / 终端）
//!   · 底部居中毛玻璃 Dock：悬停放大 + 名称气泡，选中的应用下方有小圆点
//!   · 点菜单栏可下拉菜单；「关于本机」「键盘快捷键」是居中圆角卡片窗口（带红黄绿交通灯）
//!
//! 绘制全部落到 store.c 暴露的 wjz_ui_* 上（本模块不认识 framebuffer / settings），
//! 内核侧事实接口（时间时区/版本/用户名/启动应用）在 desktop.c 的胶水里。
//!
//! 重绘策略和旧桌面一致：只在状态真的变了才动屏幕，而且只重画受影响的那一块
//! （Dock 区域 / 某个桌面图标格 / 菜单栏条 / 下拉面板 / 窗口卡片），避免整屏闪。

extern "C" {
    fn wjz_ui_size(w: *mut i32, h: *mut i32);
    fn wjz_ui_fill(x: i32, y: i32, w: i32, h: i32, rgb: u32);
    fn wjz_ui_blend(x: i32, y: i32, w: i32, h: i32, rgb: u32, alpha: i32);
    fn wjz_ui_text_tr(x: i32, y: i32, s: *const u8, scale: i32, fg: u32);
    fn wjz_ui_text_w(s: *const u8, scale: i32) -> i32;
    fn wjz_ui_enter();
    fn wjz_ui_leave();
    fn wjz_ui_cursor(mode: i32, x: i32, y: i32);
    fn wjz_ui_read(t: *mut i32, key: *mut u32, ch: *mut i32,
                   x: *mut i32, y: *mut i32,
                   buttons: *mut i32, wheel: *mut i32) -> i32;
    fn wjz_ui_poll(timeout_ms: i32, t: *mut i32, key: *mut u32, ch: *mut i32,
                   x: *mut i32, y: *mut i32,
                   buttons: *mut i32, wheel: *mut i32) -> i32;
    fn wjz_ui_now_ms() -> i32;
    fn wjz_ui_dim(x: i32, y: i32, w: i32, h: i32, num: i32, den: i32);
    fn wjz_ui_bg_save() -> i32;
    fn wjz_ui_bg_restore();
    fn wjz_ui_bg_restore_rect(x: i32, y: i32, w: i32, h: i32);
    fn wjz_ui_home_save() -> i32;
    fn wjz_ui_home_restore() -> i32;
    fn wjz_ui_dbg(code: i32);
    fn wjz_ui_vfs_listdir(path: *const u8, idx: i32, name: *mut u8, max: i32, is_dir: *mut i32) -> i32;
    fn wjz_ui_vfs_is_dir(path: *const u8) -> i32;
    fn wjz_load_file(path: *const u8, buf: *mut u8, cap: i32, out_len: *mut i32) -> i32;
    fn wjz_save_file(path: *const u8, data: *const u8, len: i32) -> i32;
    fn wjz_ext2_ready() -> i32;
    fn wjz_desk_power(action: i32) -> i32;

    fn wjz_net_ready() -> i32;
    fn wjz_desk_time(y: *mut i32, mo: *mut i32, d: *mut i32, wd: *mut i32,
                     hh: *mut i32, mm: *mut i32, tz: *mut i32) -> i32;
    fn wjz_desk_version() -> *const u8;
    fn wjz_desk_user() -> *const u8;
    fn wjz_desk_launch(app: i32);
}

/* ── 屏幕尺寸（进入时设置，剪裁用） ───────────────────────── */
static mut SW: i32 = 1024;
static mut SH: i32 = 768;

/* ── 配色 ─────────────────────────────────────────────────── */
const WHITE: u32 = 0xFFFFFF;
const INK: u32 = 0x1B1D24;
const SUBINK: u32 = 0x676C7A;
const VALINK: u32 = 0x252831;
const ACCENT: u32 = 0x1E6BFF;

/* ── 文案（NUL 结尾，直接喂 C；Rust 的 b"..." 只收 ASCII） ── */
const T_BRAND: &[u8] = "WJZOS\0".as_bytes();
const T_FILE: &[u8] = "文件\0".as_bytes();
const T_VIEW: &[u8] = "显示\0".as_bytes();
const T_HELP: &[u8] = "帮助\0".as_bytes();
const T_ABOUT: &[u8] = "关于本机\0".as_bytes();
const T_KEYS: &[u8] = "键盘快捷键\0".as_bytes();
const T_CLOSE_HINT: &[u8] = "按 Esc 或点击左上角红点关闭\0".as_bytes();
const T_NET_ON: &[u8] = "已连接\0".as_bytes();
const T_NET_OFF: &[u8] = "未连接\0".as_bytes();
const T_GUEST: &[u8] = "访客\0".as_bytes();
const T_STAGE: &[u8] = "台前调度\0".as_bytes();
const T_STAGE_SUB: &[u8] = "前台应用继续运行 · 后台应用自动挂起\0".as_bytes();
const T_STAGE_HINT: &[u8] = "← → 选择   Enter 切到前台   中键/Delete 关闭   Esc 返回\0".as_bytes();
const T_HOME: &[u8] = "桌面\0".as_bytes();
const T_SAVE: &[u8] = "保存\0".as_bytes();
const T_CALC_NOTE: &[u8] = "整数计算 · Enter 等于 · C 清空\0".as_bytes();

const WDAY: [&[u8]; 7] = [
    "周四".as_bytes(), "周五".as_bytes(), "周六".as_bytes(),
    "周日".as_bytes(), "周一".as_bytes(), "周二".as_bytes(), "周三".as_bytes(),
];

/* ── 菜单动作 ─────────────────────────────────────────────── */
const A_NONE: i32 = 0;
const A_ABOUT: i32 = 1;
const A_STORE: i32 = 2;
const A_SETTINGS: i32 = 3;
const A_TERMINAL: i32 = 4;
const A_REPAINT: i32 = 5;
const A_DEFAULT: i32 = 6;
const A_KEYS: i32 = 7;
const A_FILES: i32 = 8;
const A_NOTES: i32 = 9;
const A_CALC: i32 = 10;
const A_STAGE: i32 = 11;
const A_REBOOT: i32 = 12;
const A_POWEROFF: i32 = 13;

#[derive(Clone, Copy)]
struct MItem {
    label: &'static [u8],
    act: i32,
}
const NUL: &[u8] = "\0".as_bytes();
const SEP: MItem = MItem { label: NUL, act: A_NONE };

const MENU0: [MItem; 13] = [
    MItem { label: "关于本机\0".as_bytes(), act: A_ABOUT },
    MItem { label: "台前调度\0".as_bytes(), act: A_STAGE },
    SEP,
    MItem { label: "打开文件\0".as_bytes(), act: A_FILES },
    MItem { label: "备忘录\0".as_bytes(), act: A_NOTES },
    MItem { label: "计算器\0".as_bytes(), act: A_CALC },
    SEP,
    MItem { label: "打开应用商店\0".as_bytes(), act: A_STORE },
    MItem { label: "打开系统设置\0".as_bytes(), act: A_SETTINGS },
    MItem { label: "回到命令行\0".as_bytes(), act: A_TERMINAL },
    SEP,
    MItem { label: "重新启动…\0".as_bytes(), act: A_REBOOT },
    MItem { label: "关机…\0".as_bytes(), act: A_POWEROFF },
];
const MENU1: [MItem; 9] = [
    MItem { label: "打开文件\0".as_bytes(), act: A_FILES },
    MItem { label: "新建备忘录\0".as_bytes(), act: A_NOTES },
    MItem { label: "打开计算器\0".as_bytes(), act: A_CALC },
    SEP,
    MItem { label: "打开应用商店\0".as_bytes(), act: A_STORE },
    MItem { label: "打开系统设置\0".as_bytes(), act: A_SETTINGS },
    MItem { label: "打开终端\0".as_bytes(), act: A_TERMINAL },
    SEP,
    MItem { label: "台前调度\0".as_bytes(), act: A_STAGE },
];
const MENU2: [MItem; 3] = [
    MItem { label: "台前调度\0".as_bytes(), act: A_STAGE },
    MItem { label: "重新绘制桌面\0".as_bytes(), act: A_REPAINT },
    MItem { label: "选回应用商店\0".as_bytes(), act: A_DEFAULT },
];
const MENU3: [MItem; 3] = [
    MItem { label: "键盘快捷键\0".as_bytes(), act: A_KEYS },
    MItem { label: "关于本机\0".as_bytes(), act: A_ABOUT },
    MItem { label: "台前调度\0".as_bytes(), act: A_STAGE },
];

/* 桌面右键菜单 */
const MENU_CTX: [MItem; 16] = [
    MItem { label: "打开文件\0".as_bytes(), act: A_FILES },
    MItem { label: "打开备忘录\0".as_bytes(), act: A_NOTES },
    MItem { label: "打开计算器\0".as_bytes(), act: A_CALC },
    SEP,
    MItem { label: "打开应用商店\0".as_bytes(), act: A_STORE },
    MItem { label: "打开系统设置\0".as_bytes(), act: A_SETTINGS },
    MItem { label: "打开终端\0".as_bytes(), act: A_TERMINAL },
    SEP,
    MItem { label: "台前调度\0".as_bytes(), act: A_STAGE },
    MItem { label: "键盘快捷键\0".as_bytes(), act: A_KEYS },
    MItem { label: "关于本机\0".as_bytes(), act: A_ABOUT },
    SEP,
    MItem { label: "重新绘制桌面\0".as_bytes(), act: A_REPAINT },
    SEP,
    MItem { label: "重新启动…\0".as_bytes(), act: A_REBOOT },
    MItem { label: "关机…\0".as_bytes(), act: A_POWEROFF },
];

fn ctx_act(idx: i32) -> i32 {
    let mut k = 0i32;
    for it in MENU_CTX.iter() {
        if it.act != A_NONE {
            if k == idx { return it.act; }
            k += 1;
        }
    }
    A_NONE
}

fn ctx_count() -> i32 {
    let mut n = 0i32;
    for it in MENU_CTX.iter() {
        if it.act != A_NONE { n += 1; }
    }
    n
}

fn ctx_next(cur: i32, dir: i32) -> i32 {
    let n = ctx_count();
    if n <= 0 { return -1; }
    if cur < 0 { return if dir > 0 { 0 } else { n - 1 }; }
    let v = (cur + dir) % n;
    if v < 0 { v + n } else { v }
}

fn menu_items(m: i32) -> &'static [MItem] {
    match m {
        0 => &MENU0,
        1 => &MENU1,
        2 => &MENU2,
        3 => &MENU3,
        _ => &MENU2,
    }
}

fn menu_act(m: i32, idx: i32) -> i32 {
    let mut k = 0i32;
    for it in menu_items(m).iter() {
        if it.act != A_NONE {
            if k == idx {
                return it.act;
            }
            k += 1;
        }
    }
    A_NONE
}

fn actionable_count(m: i32) -> i32 {
    let mut n = 0i32;
    for it in menu_items(m).iter() {
        if it.act != A_NONE {
            n += 1;
        }
    }
    n
}

fn next_item(m: i32, cur: i32, dir: i32) -> i32 {
    let n = actionable_count(m);
    if n <= 0 {
        return -1;
    }
    if cur < 0 {
        return if dir > 0 { 0 } else { n - 1 };
    }
    let v = (cur + dir) % n;
    if v < 0 { v + n } else { v }
}

const APP_NONE: i32 = -1;
const APP_FILES: i32 = 0;
const APP_NOTES: i32 = 1;
const APP_CALC: i32 = 2;
const APP_STORE: i32 = 3;
const APP_SET: i32 = 4;
const APP_TERM: i32 = 5;
const NAPPS: usize = 6;
const NDI: usize = 4;          /* 桌面右侧图标数：文件/备忘录/计算器/应用商店 */
const DOCK_SLOTS: i32 = 7;     /* 6 个应用 + 1 个台前调度入口 */

/* ── 应用 ─────────────────────────────────────────────────── */
#[derive(Clone, Copy)]
struct AppDef {
    name: &'static [u8],
    glyph: &'static [u8],
    gscale: i32,
    top: u32,
    bot: u32,
}
const APPS: [AppDef; NAPPS] = [
    AppDef { name: "文件\0".as_bytes(), glyph: "文\0".as_bytes(), gscale: 2, top: 0x66DAFF, bot: 0x1C6EE0 },
    AppDef { name: "备忘录\0".as_bytes(), glyph: "记\0".as_bytes(), gscale: 2, top: 0xFFE07A, bot: 0xEFA21C },
    AppDef { name: "计算器\0".as_bytes(), glyph: "计\0".as_bytes(), gscale: 2, top: 0xB9C2D6, bot: 0x4A546A },
    AppDef { name: "应用商店\0".as_bytes(), glyph: "店\0".as_bytes(), gscale: 2, top: 0x4FB0FF, bot: 0x0B63D6 },
    AppDef { name: "设置\0".as_bytes(), glyph: "设\0".as_bytes(), gscale: 2, top: 0xB7BECC, bot: 0x5F687B },
    AppDef { name: "终端\0".as_bytes(), glyph: ">_\0".as_bytes(), gscale: 2, top: 0x444C5A, bot: 0x0F1218 },
];

/* ── 几何常量 ─────────────────────────────────────────────── */
const SLOT: i32 = 66;
const TILE: i32 = 52;
const HOVER_TILE: i32 = 60;
const DOCK_PAD: i32 = 12;
const DOCK_H: i32 = 72;
const DI_TILE: i32 = 56;
const DI_STEP: i32 = 112;
const MI_H: i32 = 27;
const SEP_H: i32 = 9;
const DD_PAD: i32 = 6;

const WIN_NONE: i32 = 0;
const WIN_ABOUT: i32 = 1;
const WIN_KEYS: i32 = 2;

#[derive(Clone, Copy)]
struct Geo {
    w: i32,
    h: i32,
    mb: i32,       /* 菜单栏高度 */
    horizon: i32,  /* 地平线 y */
    dock_x: i32,
    dock_y: i32,
    dock_w: i32,
    dock_h: i32,
}

fn geo(w: i32, h: i32) -> Geo {
    let big = h >= 600;
    let mb = if big { 28 } else { 24 };
    let dock_w = DOCK_SLOTS * SLOT + 2 * DOCK_PAD;
    let dock_h = if big { DOCK_H } else { 60 };
    let dock_x = (w - dock_w) / 2;
    let dock_y = h - if big { 14 } else { 8 } - dock_h;
    let horizon = h * 62 / 100;
    Geo { w, h, mb, horizon, dock_x, dock_y, dock_w, dock_h }
}

struct Desk {
    sel: usize,        /* 0..5 = APPS, 6 = 台前调度入口 */
    hover_dock: i32,
    hover_desk: i32,
    menu_open: i32,    /* -1 关闭, 0..3 菜单序号 */
    hover_item: i32,   /* 下拉里高亮的可点项序号 (-1 无) */
    win: i32,          /* WIN_* */
    last_mx: i32,
    last_my: i32,
    ctx_open: bool,    /* 桌面右键菜单 */
    ctx_x: i32,
    ctx_y: i32,
    ctx_hover: i32,
    /* ── 前台调度 ── */
    fg: i32,                    /* APP_NONE=桌面, 0..5=前台应用 */
    running: [bool; NAPPS],
    used_tick: [u32; NAPPS],
    use_seq: u32,
    sw_open: bool,
    sw_sel: i32,                /* 台前调度里选中的卡片序号 */
    sw_order: [i32; NAPPS],
    sw_prev: i32,
    sw_t0: i32,
    sw_drag: i32,               /* 正在上滑关闭的卡片序号, -1 无 */
    sw_dy: i32,
    /* ── 启动/关闭缩放动画 ── */
    anim: i32,                  /* 0 无, 1 启动放大, 2 回到桌面缩小 */
    anim_app: i32,
    anim_t0: i32,
    anim_dur: i32,
    ax0: i32, ay0: i32, aw0: i32, ah0: i32,
    ax1: i32, ay1: i32, aw1: i32, ah1: i32,
    anim_from_sw: bool,
    anim_exit: bool,            /* 终端动画结束后退出桌面回命令行 */
    anim_px: i32, anim_py: i32, anim_pw: i32, anim_ph: i32,
    anim_last: i32,
    anim_frame: i32, anim_frames: i32,
    /* ── 底部 Home 手势 ── */
    press_home: bool,
    press_y0: i32,
    press_x0: i32,
    drag_dy: i32,
    /* ── 文件应用 ── */
    files_sel: i32,
    files_scroll: i32,
    files_n: i32,
    files_msg: [u8; 64],
    /* ── 备忘录 ── */
    note_dirty: bool,
    note_status: [u8; 64],
    note_status_t: i32,
    /* ── 计算器 ── */
    calc_cur: i64,
    calc_acc: i64,
    calc_op: u8,
    calc_fresh: bool,
    calc_err: bool,
}

/* ── 小数学 ───────────────────────────────────────────────── */
fn imin(a: i32, b: i32) -> i32 { if a < b { a } else { b } }
fn imax(a: i32, b: i32) -> i32 { if a > b { a } else { b } }

fn isqrt(v: i32) -> i32 {
    if v <= 0 { return 0; }
    let mut bit = 1i32 << 20;
    while bit > v { bit >>= 2; }
    let mut n = v;
    let mut r = 0i32;
    while bit != 0 {
        if n >= r + bit {
            n -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    r
}

fn mix(a: u32, b: u32, t: i32, total: i32) -> u32 {
    if total <= 0 { return a; }
    let tt = if t < 0 { 0 } else if t > total { total } else { t };
    let ar = ((a >> 16) & 0xFF) as i32;
    let ag = ((a >> 8) & 0xFF) as i32;
    let ab = (a & 0xFF) as i32;
    let br = ((b >> 16) & 0xFF) as i32;
    let bg = ((b >> 8) & 0xFF) as i32;
    let bb = (b & 0xFF) as i32;
    let r = ar + (br - ar) * tt / total;
    let g = ag + (bg - ag) * tt / total;
    let bl = ab + (bb - ab) * tt / total;
    ((r as u32) << 16) | ((g as u32) << 8) | (bl as u32)
}

/* 正弦表 0..180° 共 33 点 (步长 5.625°)，返回值 -1024..1024 */
const SIN33: [i32; 33] = [
    0, 98, 200, 297, 392, 483, 569, 650, 724, 791, 851, 903, 946, 980, 1005, 1020, 1024,
    1020, 1005, 980, 946, 903, 851, 791, 724, 650, 569, 483, 392, 297, 200, 98, 0,
];

fn sin_deg(d: i32) -> i32 {
    let mut a = d % 360;
    if a < 0 { a += 360; }
    let neg = a >= 180;
    let dd = if neg { a - 180 } else { a };
    let pos = dd * 32 * 256 / 180;
    let idx = (pos >> 8) as usize;
    let frac = pos & 255;
    let a0 = SIN33[idx];
    let a1 = SIN33[idx + 1];
    let v = a0 + (a1 - a0) * frac / 256;
    if neg { -v } else { v }
}

/* ── 小字符串缓冲（NUL 结尾，不分配） ─────────────────────── */
struct SBuf {
    b: [u8; 80],
    n: usize,
}
impl SBuf {
    fn new() -> SBuf { SBuf { b: [0u8; 80], n: 0 } }
    fn ch(&mut self, c: u8) {
        if self.n + 1 < self.b.len() {
            self.b[self.n] = c;
            self.n += 1;
            self.b[self.n] = 0;
        }
    }
    fn s(&mut self, s: &[u8]) {
        for &c in s {
            self.ch(c);
        }
    }
    fn i(&mut self, v: i32, minw: usize) {
        let mut tmp = [0u8; 12];
        let mut k = 0usize;
        let neg = v < 0;
        let mut u = if neg { -(v as i64) } else { v as i64 };
        if u == 0 {
            tmp[0] = b'0';
            k = 1;
        }
        while u > 0 && k < 10 {
            tmp[k] = b'0' + (u % 10) as u8;
            u /= 10;
            k += 1;
        }
        if neg { self.ch(b'-'); }
        let mut pad = if minw > k { minw - k } else { 0 };
        while pad > 0 { self.ch(b'0'); pad -= 1; }
        while k > 0 {
            k -= 1;
            self.ch(tmp[k]);
        }
    }
    fn p(&self) -> *const u8 { self.b.as_ptr() }
    fn tw(&self) -> i32 {
        unsafe { wjz_ui_text_w(self.b.as_ptr(), 1) }
    }
}

unsafe fn cstr_bytes<'a>(p: *const u8) -> &'a [u8] {
    if p.is_null() { return b""; }
    let mut n = 0usize;
    while n < 128 && *p.add(n) != 0 { n += 1; }
    core::slice::from_raw_parts(p, n)
}

/* ── 绘制原语（都带屏幕剪裁） ─────────────────────────────── */
unsafe fn fill(x: i32, y: i32, w: i32, h: i32, c: u32) {
    if w <= 0 || h <= 0 { return; }
    let sw = SW;
    let sh = SH;
    let mut x0 = x;
    let mut y0 = y;
    let mut x1 = x + w;
    let mut y1 = y + h;
    if x0 < 0 { x0 = 0; }
    if y0 < 0 { y0 = 0; }
    if x1 > sw { x1 = sw; }
    if y1 > sh { y1 = sh; }
    if x1 <= x0 || y1 <= y0 { return; }
    wjz_ui_fill(x0, y0, x1 - x0, y1 - y0, c);
}

unsafe fn blend(x: i32, y: i32, w: i32, h: i32, c: u32, a: i32) {
    if w <= 0 || h <= 0 || a <= 0 { return; }
    let sw = SW;
    let sh = SH;
    let mut x0 = x;
    let mut y0 = y;
    let mut x1 = x + w;
    let mut y1 = y + h;
    if x0 < 0 { x0 = 0; }
    if y0 < 0 { y0 = 0; }
    if x1 > sw { x1 = sw; }
    if y1 > sh { y1 = sh; }
    if x1 <= x0 || y1 <= y0 { return; }
    wjz_ui_blend(x0, y0, x1 - x0, y1 - y0, c, a);
}

unsafe fn blend_clip(x: i32, y: i32, w: i32, h: i32, c: u32, a: i32, cx0: i32, cx1: i32) {
    let mut a0 = x;
    let mut b0 = x + w;
    if a0 < cx0 { a0 = cx0; }
    if b0 > cx1 { b0 = cx1; }
    if b0 > a0 {
        blend(a0, y, b0 - a0, h, c, a);
    }
}

/* 圆角矩形：每行按圆角收边 (dx 为这一行左右各缩进多少) */
fn rr_dx(i: i32, h: i32, r: i32) -> i32 {
    if r <= 0 { return 0; }
    let mut dy = -1i32;
    if i < r { dy = r - 1 - i; }
    else if i >= h - r { dy = i - (h - r); }
    if dy < 0 { return 0; }
    let v = r * r - dy * dy;
    if v <= 0 { r } else { r - isqrt(v) }
}

unsafe fn rrect_grad(x: i32, y: i32, w: i32, h: i32, r: i32, ct: u32, cb: u32) {
    let rr = if r * 2 > h { h / 2 } else if r * 2 > w { w / 2 } else { r };
    let mut i = 0i32;
    while i < h {
        let dx = rr_dx(i, h, rr);
        if w - 2 * dx > 0 {
            fill(x + dx, y + i, w - 2 * dx, 1, mix(ct, cb, i, if h > 1 { h - 1 } else { 1 }));
        }
        i += 1;
    }
}

unsafe fn blend_rrect(x: i32, y: i32, w: i32, h: i32, r: i32, c: u32, a: i32) {
    if w <= 0 || h <= 0 { return; }
    let rr = if r * 2 > h { h / 2 } else if r * 2 > w { w / 2 } else { r };
    let mut i = 0i32;
    while i < h {
        let dx = rr_dx(i, h, rr);
        if w - 2 * dx > 0 {
            blend(x + dx, y + i, w - 2 * dx, 1, c, a);
        }
        i += 1;
    }
}

unsafe fn disc(cx: i32, cy: i32, r: i32, c: u32) {
    if r <= 0 { return; }
    let mut dy = -r;
    while dy <= r {
        let half = isqrt(r * r - dy * dy);
        fill(cx - half, cy + dy, 2 * half + 1, 1, c);
        dy += 1;
    }
}

unsafe fn circle_blend(g: &Geo, cx: i32, cy: i32, r: i32, c: u32, a: i32,
                       x0: i32, y0: i32, x1: i32, y1: i32) {
    if r <= 0 { return; }
    let mut dy = -r;
    while dy <= r {
        let yy = cy + dy;
        if yy >= y0 && yy < y1 && yy >= 0 && yy < g.h {
            let half = isqrt(r * r - dy * dy);
            blend_clip(cx - half, yy, 2 * half + 1, 1, c, a, x0, x1);
        }
        dy += 1;
    }
}

unsafe fn txt(x: i32, y: i32, s: &[u8], scale: i32, col: u32) {
    if x < 0 || y < 0 { return; }
    wjz_ui_text_tr(x, y, s.as_ptr(), scale, col);
}

unsafe fn txt_p(x: i32, y: i32, p: *const u8, scale: i32, col: u32) {
    if x < 0 || y < 0 || p.is_null() { return; }
    wjz_ui_text_tr(x, y, p, scale, col);
}

unsafe fn txt_w(s: &[u8], scale: i32) -> i32 {
    wjz_ui_text_w(s.as_ptr(), scale)
}

/* 带 1px 右下投影的文字（浅色字压在渐变壁纸上） */
unsafe fn txt_sh(x: i32, y: i32, s: &[u8], scale: i32, fg: u32, sh: u32) {
    txt(x + 1, y + 1, s, scale, sh);
    txt(x, y, s, scale, fg);
}

/* 伪粗体：同一行画两遍，右移 1px */
unsafe fn txt_b(x: i32, y: i32, s: &[u8], scale: i32, fg: u32) {
    txt(x, y, s, scale, fg);
    txt(x + 1, y, s, scale, fg);
}

unsafe fn cur_hide() { wjz_ui_cursor(0, 0, 0); }
unsafe fn cur_show() { wjz_ui_cursor(1, 0, 0); }

fn rects_overlap(ax: i32, ay: i32, aw: i32, ah: i32,
                 bx: i32, by: i32, bw: i32, bh: i32) -> bool {
    ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah
}

/* ── 时钟 ─────────────────────────────────────────────────── */
#[derive(Clone, Copy)]
struct Clock {
    y: i32,
    mo: i32,
    d: i32,
    wd: i32,
    hh: i32,
    mi: i32,
    tz: i32,
}

fn read_clock() -> Clock {
    let (mut y, mut mo, mut d, mut wd, mut hh, mut mm, mut tz) = (0, 0, 0, 0, 0, 0, 0);
    unsafe { wjz_desk_time(&mut y, &mut mo, &mut d, &mut wd, &mut hh, &mut mm, &mut tz); }
    Clock { y, mo, d, wd, hh, mi: mm, tz }
}

fn minute_id(c: &Clock) -> i64 {
    (c.y as i64) * 100_000_000 + (c.mo as i64) * 1_000_000 + (c.d as i64) * 10_000
        + (c.hh as i64) * 100 + (c.mi as i64)
}

fn clock_buf(c: &Clock) -> SBuf {
    let mut b = SBuf::new();
    b.i(c.mo, 0);
    b.s("月".as_bytes());
    b.i(c.d, 0);
    b.s("日 ".as_bytes());
    if c.wd >= 0 && c.wd < 7 {
        b.s(WDAY[c.wd as usize]);
        b.s(b" ");
    }
    b.i(c.hh, 2);
    b.s(b":");
    b.i(c.mi, 2);
    b
}

/* ═══════════════════════════════════════════════════════════
 *  壁纸：暮色天空 + 太阳 + 湖面 + 三层山峦
 *  全部是 (x, y) 的纯函数，所以任意矩形都能原样重画出来。
 * ═══════════════════════════════════════════════════════════ */
const SKY_STOPS: [(i32, u32); 6] = [
    (0, 0x0E1846),
    (240, 0x25256E),
    (480, 0x52398F),
    (680, 0x8F4792),
    (840, 0xCE6380),
    (1000, 0xF4A05E),
];
const WATER_STOPS: [(i32, u32); 5] = [
    (0, 0x8A5684),
    (120, 0x564282),
    (420, 0x2C2C6C),
    (760, 0x171C4C),
    (1000, 0x0A0F2C),
];

fn grad_stops(stops: &[(i32, u32)], t: i32) -> u32 {
    let n = stops.len();
    if n == 0 { return 0; }
    if t <= stops[0].0 { return stops[0].1; }
    if t >= stops[n - 1].0 { return stops[n - 1].1; }
    let mut i = 0usize;
    while i + 1 < n {
        if t < stops[i + 1].0 {
            let (p0, c0) = stops[i];
            let (p1, c1) = stops[i + 1];
            return mix(c0, c1, t - p0, p1 - p0);
        }
        i += 1;
    }
    stops[n - 1].1
}

fn sky_at(g: &Geo, y: i32) -> u32 {
    grad_stops(&SKY_STOPS, y * 1000 / imax(g.horizon, 1))
}

fn water_at(g: &Geo, y: i32) -> u32 {
    let span = g.h - g.horizon;
    if span <= 1 { return 0x0A0F2C; }
    grad_stops(&WATER_STOPS, (y - g.horizon) * 1000 / span)
}

fn sun_cx(g: &Geo) -> i32 { g.w * 66 / 100 }
fn sun_r(g: &Geo) -> i32 { imax(g.h * 7 / 100, 20) }
fn sun_cy(g: &Geo) -> i32 { g.horizon - g.h * 5 / 100 }

/* 山脊高度（地平线以上多少像素） */
fn ridge_h(layer: i32, x: i32, g: &Geo) -> i32 {
    let k = g.h * 100 / 768;
    let wk = imax(g.w, 320);
    let v = match layer {
        0 => {
            let a1 = x * 36000 / (wk * 80) + 20;
            let a2 = x * 36000 / (wk * 31) + 140;
            let a3 = x * 36000 / (wk * 13) + 220;
            let base = 56 * k / 100;
            base + (28 * sin_deg(a1) / 1024) * k / 100
                 + (14 * sin_deg(a2) / 1024) * k / 100
                 + (4 * sin_deg(a3) / 1024) * k / 100
        }
        1 => {
            let a1 = x * 36000 / (wk * 55) + 210;
            let a2 = x * 36000 / (wk * 24) + 60;
            let base = 30 * k / 100;
            base + (22 * sin_deg(a1) / 1024) * k / 100
                 + (11 * sin_deg(a2) / 1024) * k / 100
        }
        _ => {
            let a1 = x * 36000 / (wk * 38) + 80;
            let a2 = x * 36000 / (wk * 17) + 300;
            let base = 14 * k / 100;
            base + (11 * sin_deg(a1) / 1024) * k / 100
                 + (6 * sin_deg(a2) / 1024) * k / 100
        }
    };
    if v < 5 { 5 } else { v }
}

unsafe fn draw_stars(g: &Geo, x0: i32, y0: i32, x1: i32, y1: i32) {
    let max_y = g.mb + (g.horizon - g.mb) * 60 / 100;
    let span_y = max_y - g.mb;
    if span_y <= 4 { return; }
    let mut seed: u32 = 0x5EED_1234;
    let rad = g.h * 14 / 100;
    let scx = sun_cx(g);
    let scy = sun_cy(g);
    let mut i = 0;
    while i < 76 {
        seed = seed.wrapping_mul(1664525).wrapping_add(1013904223);
        let sx = ((seed >> 8) as i32) % g.w;
        seed = seed.wrapping_mul(1664525).wrapping_add(1013904223);
        let sy = g.mb + ((seed >> 8) as i32) % span_y;
        seed = seed.wrapping_mul(1664525).wrapping_add(1013904223);
        let br = ((seed >> 8) % 100) as i32;
        let dx = sx - scx;
        let dy = sy - scy;
        if dx * dx + dy * dy >= rad * rad {
            if sx >= x0 && sx < x1 - 1 && sy >= y0 && sy < y1 - 1 {
                let al = 60 + br * 120 / 100;
                if br > 84 {
                    blend(sx, sy, 2, 2, 0xFFFFFF, al);
                } else {
                    blend(sx, sy, 1, 1, 0xFFFFFF, al);
                }
            }
        }
        i += 1;
    }
}

unsafe fn draw_sun(g: &Geo, x0: i32, y0: i32, x1: i32, y1: i32) {
    let cx = sun_cx(g);
    let cy = sun_cy(g);
    let r = sun_r(g);
    /* 光晕：由外向内叠加 */
    circle_blend(g, cx, cy, r * 19 / 10, 0xFFB878, 15, x0, y0, x1, y1);
    circle_blend(g, cx, cy, r * 14 / 10, 0xFFC27E, 24, x0, y0, x1, y1);
    circle_blend(g, cx, cy, r * 115 / 100, 0xFFD08C, 38, x0, y0, x1, y1);
    /* 本体：上浅下暖的圆盘 */
    let mut yy = cy - r;
    while yy <= cy + r {
        if yy >= y0 && yy < y1 && yy >= 0 && yy < g.h {
            let dy = yy - cy;
            let half = isqrt(r * r - dy * dy);
            let t = (dy + r) * 100 / imax(2 * r, 1);
            let col = mix(0xFFF2C8, 0xFFB45F, t, 100);
            blend_clip(cx - half, yy, 2 * half + 1, 1, col, 246, x0, x1);
        }
        yy += 1;
    }
}

unsafe fn draw_reflect(g: &Geo, yy: i32, x0: i32, x1: i32) {
    let dist = yy - g.horizon;
    if dist < 0 { return; }
    let wh = g.h - g.horizon;
    if wh <= 1 { return; }
    if dist * 100 / wh > 76 { return; }
    if dist % 5 >= 3 { return; }
    let r = sun_r(g);
    let mut halfw = r - dist * r * 96 / 100 / wh;
    if halfw < 2 { halfw = 2; }
    let off = sin_deg(yy * 3 + 17) * (dist / 16 + 1) / 1024;
    let alpha = 126 - dist * 112 / wh;
    if alpha < 10 { return; }
    let cx = sun_cx(g) + off;
    blend_clip(cx - halfw, yy, 2 * halfw, 1, 0xFFC07A, alpha, x0, x1);
    let hw2 = halfw / 2;
    if hw2 >= 1 {
        blend_clip(cx - hw2, yy, 2 * hw2, 1, 0xFFEFC4, alpha * 3 / 4, x0, x1);
    }
}

unsafe fn paint_ridge(layer: i32, col: u32, g: &Geo,
                      x0: i32, y0: i32, x1: i32, y1: i32) {
    let mut xx = x0;
    while xx < x1 {
        let rh = ridge_h(layer, xx, g);
        let ry = g.horizon - rh;
        if ry < y1 {
            let ys = if ry > y0 { ry } else { y0 };
            if ys < y1 {
                fill(xx, ys, 1, y1 - ys, col);
            }
        }
        xx += 1;
    }
}

/* 把壁纸的任意矩形原样画出来（局部恢复全靠它） */
unsafe fn paint_wall_rect(g: &Geo, rx: i32, ry: i32, rw: i32, rh: i32) {
    let mut x0 = rx;
    let mut y0 = ry;
    let mut x1 = rx + rw;
    let mut y1 = ry + rh;
    if x0 < 0 { x0 = 0; }
    if y0 < 0 { y0 = 0; }
    if x1 > g.w { x1 = g.w; }
    if y1 > g.h { y1 = g.h; }
    if x1 <= x0 || y1 <= y0 { return; }

    let hy = g.horizon;
    let sky_y1 = imin(y1, hy);
    let mut yy = y0;
    while yy < sky_y1 {
        fill(x0, yy, x1 - x0, 1, sky_at(g, yy));
        yy += 1;
    }
    if y0 < sky_y1 {
        draw_stars(g, x0, y0, x1, sky_y1);
        draw_sun(g, x0, y0, x1, sky_y1);
    }
    let wat_y0 = imax(y0, hy);
    let mut yy = wat_y0;
    while yy < y1 {
        fill(x0, yy, x1 - x0, 1, water_at(g, yy));
        draw_reflect(g, yy, x0, x1);
        yy += 1;
    }
    let ridge_y1 = imin(y1, hy);
    if ridge_y1 > y0 {
        paint_ridge(0, 0x8E4F92, g, x0, y0, x1, ridge_y1);
        paint_ridge(1, 0x513787, g, x0, y0, x1, ridge_y1);
        paint_ridge(2, 0x27215A, g, x0, y0, x1, ridge_y1);
    }
}

/* ═══════════════════════════════════════════════════════════
 *  菜单栏
 * ═══════════════════════════════════════════════════════════ */
fn bar_titles(g: &Geo) -> ([i32; 4], [i32; 4]) {
    let mut xs = [0i32; 4];
    let mut ws = [0i32; 4];
    unsafe {
        ws[0] = txt_w(T_BRAND, 1);
        xs[0] = 40;
        ws[1] = txt_w(T_FILE, 1);
        xs[1] = xs[0] + ws[0] + 24;
        ws[2] = txt_w(T_VIEW, 1);
        xs[2] = xs[1] + ws[1] + 24;
        ws[3] = txt_w(T_HELP, 1);
        xs[3] = xs[2] + ws[2] + 24;
    }
    let _ = g;
    (xs, ws)
}

fn title_hit(g: &Geo, x: i32) -> i32 {
    let (xs, ws) = bar_titles(g);
    let mut i = 0usize;
    while i < 4 {
        let a = if i == 0 { 6 } else { xs[i] - 10 };
        let b = xs[i] + ws[i] + 10;
        if x >= a && x < b {
            return i as i32;
        }
        i += 1;
    }
    -1
}

/* Wi-Fi 弧线图标：底点 (cx, base_y) 向上三道弧 */
unsafe fn draw_wifi(cx: i32, base_y: i32, on: bool) {
    let col = if on { WHITE } else { 0x8D96B5 };
    let dot = if on { WHITE } else { 0x7C86A6 };
    disc(cx, base_y, 2, dot);
    let radii: [i32; 3] = [5, 9, 13];
    let mut k = 0usize;
    while k < 3 {
        let r = radii[k];
        let span = r * 3 / 4;
        let th = if r >= 9 { 2 } else { 1 };
        let mut dx = -span;
        while dx <= span {
            let dy = isqrt(r * r - dx * dx);
            let yy = base_y - dy;
            if yy >= 2 {
                fill(cx + dx, yy - th + 1, 1, th, col);
            }
            dx += 1;
        }
        k += 1;
    }
}

unsafe fn paint_menubar(g: &Geo, d: &Desk, clock: &Clock) {
    paint_wall_rect(g, 0, 0, g.w, g.mb);
    blend(0, 0, g.w, g.mb, 0x0A0F24, 90);
    blend(0, g.mb - 1, g.w, 1, 0xFFFFFF, 34);

    /* 品牌小方块 (蓝紫渐变 + 白色 W) */
    let ly = (g.mb - 18) / 2;
    rrect_grad(14, ly, 18, 18, 5, 0x6AC3FF, 0x5B54E8);
    txt(19, ly + 1, b"W\0", 1, WHITE);

    let (xs, ws) = bar_titles(g);
    let ty = (g.mb - 16) / 2;
    let mut i = 0usize;
    while i < 4 {
        if d.menu_open == i as i32 {
            blend_rrect(xs[i] - 8, 3, ws[i] + 16, g.mb - 6, 6, WHITE, 46);
        }
        if i == 0 {
            txt(xs[i], ty, T_BRAND, 1, WHITE);
        } else if i == 1 {
            txt(xs[i], ty, T_FILE, 1, WHITE);
        } else if i == 2 {
            txt(xs[i], ty, T_VIEW, 1, WHITE);
        } else {
            txt(xs[i], ty, T_HELP, 1, WHITE);
        }
        i += 1;
    }

    /* 右侧: Wi-Fi + 日期时间 */
    let cb = clock_buf(clock);
    let cw = cb.tw();
    let clock_x = g.w - 14 - cw;
    txt_p(clock_x, ty, cb.p(), 1, WHITE);
    let on = wjz_net_ready() != 0;
    draw_wifi(clock_x - 24, g.mb - 8, on);
}

/* ═══════════════════════════════════════════════════════════
 *  Dock 与图标
 * ═══════════════════════════════════════════════════════════ */
unsafe fn draw_tile(cx: i32, bottom: i32, size: i32, i: usize) {
    let app = &APPS[i];
    let x = cx - size / 2;
    let y = bottom - size;
    let r = size * 13 / 52;
    /* 落地阴影 */
    blend_rrect(x + size / 18, y + size / 10, size, size, r, 0x050818, 75);
    /* 渐变主体 */
    rrect_grad(x, y, size, size, r, app.top, app.bot);
    /* 顶部高光 */
    blend_rrect(x + size / 10, y + 1, size - size / 5, size / 6, r / 2, WHITE, 36);
    /* 字形 + 深色投影 */
    let glyph_h = 16 * app.gscale;
    let gw = txt_w(app.glyph, app.gscale);
    let gx = x + (size - gw) / 2;
    let gy = y + (size - glyph_h) / 2;
    let sh = mix(app.bot, 0x000000, 55, 100);
    txt(gx + 1, gy + 2, app.glyph, app.gscale, sh);
    txt(gx, gy, app.glyph, app.gscale, WHITE);
}

unsafe fn draw_sched_tile(cx: i32, bottom: i32, size: i32) {
    let x = cx - size / 2;
    let y = bottom - size;
    let r = size * 13 / 52;
    blend_rrect(x + size / 18, y + size / 10, size, size, r, 0x050818, 75);
    rrect_grad(x, y, size, size, r, 0x8F9BFF, 0x4637BB);
    blend_rrect(x + size / 10, y + 1, size - size / 5, size / 6, r / 2, WHITE, 36);
    /* 台前调度图标: 三个错落的小窗口 */
    let ww = size * 24 / 52;
    let wh = size * 15 / 52;
    let ox = x + size * 10 / 52;
    let oy = y + size * 20 / 52;
    blend_rrect(ox + size * 7 / 52, oy - size * 7 / 52, ww, wh, 5, WHITE, 130);
    blend_rrect(ox + size * 3 / 52, oy - size * 3 / 52, ww, wh, 5, WHITE, 185);
    rrect_grad(ox, oy, ww, wh, 5, WHITE, 0xE6E9FF);
    fill(ox + 4, oy + 4, ww - 8, 2, 0x6F7BF0);
}

unsafe fn draw_tooltip(g: &Geo, slot: i32) {
    let name = if slot == DOCK_SLOTS - 1 { T_STAGE } else if slot >= 0 && (slot as usize) < NAPPS { APPS[slot as usize].name } else { return };
    let tw = txt_w(name, 1);
    let w = tw + 18;
    let h = 24;
    let cx = g.dock_x + DOCK_PAD + SLOT / 2 + slot * SLOT;
    let x = cx - w / 2;
    let y = g.dock_y - 12 - h;
    blend_rrect(x - 2, y + 2, w + 4, h + 4, 9, 0x02040C, 80);
    blend_rrect(x, y, w, h, 8, 0x11162E, 228);
    blend_rrect(x + 1, y + 1, w - 2, h - 2, 7, 0x2A3158, 90);
    txt(x + 9, y + 4, name, 1, WHITE);
}

unsafe fn draw_dock_body(g: &Geo, d: &Desk) {
    /* 阴影 */
    blend_rrect(g.dock_x - 4, g.dock_y + 4, g.dock_w + 8, g.dock_h + 8, 24, 0x030714, 82);
    /* 毛玻璃: 1px 亮边 + 半透明白蓝主体 + 顶部内高光 */
    blend_rrect(g.dock_x - 1, g.dock_y - 1, g.dock_w + 2, g.dock_h + 2, 21, WHITE, 105);
    blend_rrect(g.dock_x, g.dock_y, g.dock_w, g.dock_h, 20, 0xE4EBFF, 64);
    blend(g.dock_x + 22, g.dock_y + 1, g.dock_w - 44, 1, WHITE, 120);

    let bottom = g.dock_y + g.dock_h - 9;
    let mut i = 0usize;
    while i < DOCK_SLOTS as usize {
        let cx = g.dock_x + DOCK_PAD + SLOT / 2 + i as i32 * SLOT;
        let hov = d.hover_dock == i as i32;
        let selected = d.sel == i;
        if selected || hov {
            let pad = 7;
            let a = if hov { 42 } else { 30 };
            blend_rrect(cx - TILE / 2 - pad, bottom - TILE - pad,
                        TILE + 2 * pad, TILE + 2 * pad, 14, WHITE, a);
        }
        let size = if hov { HOVER_TILE } else { TILE };
        if i < NAPPS {
            draw_tile(cx, bottom, size, i);
        } else {
            draw_sched_tile(cx, bottom, size);
        }
        let running = i < NAPPS && d.running[i];
        let is_fg = d.fg == i as i32 && i < NAPPS;
        if is_fg {
            let dx = cx - 3;
            blend(dx, g.dock_y + g.dock_h - 6, 6, 2, WHITE, 240);
        } else if running {
            let dx = cx - 2;
            blend(dx, g.dock_y + g.dock_h - 5, 4, 1, WHITE, 190);
        } else if selected {
            let dx = cx - 3;
            blend(dx, g.dock_y + g.dock_h - 6, 6, 1, WHITE, 225);
            blend(dx + 1, g.dock_y + g.dock_h - 5, 4, 1, WHITE, 225);
        }
        i += 1;
    }
    if d.hover_dock >= 0 && d.hover_dock < DOCK_SLOTS {
        draw_tooltip(g, d.hover_dock);
    }
}

unsafe fn repaint_dock(g: &Geo, d: &Desk) {
    let ry = g.dock_y - 58;
    paint_wall_rect(g, g.dock_x - 30, ry, g.dock_w + 60, g.h - ry);
    draw_dock_body(g, d);
}

/* 桌面右侧竖排图标 */
fn di_pos(g: &Geo, i: i32) -> (i32, i32) {
    let x = g.w - DI_TILE - 44;
    let y = g.mb + 20 + i * 102;
    (x, y)
}

unsafe fn draw_desktop_icon(g: &Geo, d: &Desk, i: usize) {
    let (tx, ty) = di_pos(g, i as i32);
    if d.hover_desk == i as i32 {
        blend_rrect(tx - 10, ty - 8, DI_TILE + 20, DI_TILE + 52, 10, WHITE, 32);
    }
    draw_tile(tx + DI_TILE / 2, ty + DI_TILE, DI_TILE, i);
    let name = APPS[i].name;
    let nw = txt_w(name, 1);
    let lx = tx + (DI_TILE - nw) / 2;
    txt_sh(lx, ty + DI_TILE + 8, name, 1, WHITE, 0x231F4A);
}

unsafe fn repaint_di(g: &Geo, d: &Desk, i: i32) {
    if i < 0 || i >= NDI as i32 { return; }
    let (tx, ty) = di_pos(g, i);
    paint_wall_rect(g, tx - 14, ty - 12, DI_TILE + 28, DI_TILE + 60);
    draw_desktop_icon(g, d, i as usize);
}

fn dock_hit(g: &Geo, x: i32, y: i32) -> i32 {
    if y < g.dock_y - 6 || y > g.h { return -1; }
    let left = g.dock_x + DOCK_PAD - 4;
    let right = g.dock_x + DOCK_PAD + DOCK_SLOTS * SLOT + 4;
    if x < left || x >= right { return -1; }
    let rel = x - (g.dock_x + DOCK_PAD);
    if rel < 0 { return 0; }
    let i = rel / SLOT;
    if i >= DOCK_SLOTS { DOCK_SLOTS - 1 } else { i }
}

fn di_hit(g: &Geo, x: i32, y: i32) -> i32 {
    let mut i = 0i32;
    while i < NDI as i32 {
        let (tx, ty) = di_pos(g, i);
        if x >= tx - 10 && x < tx + DI_TILE + 10 && y >= ty - 8 && y < ty + DI_TILE + 30 {
            return i;
        }
        i += 1;
    }
    -1
}

/* ═══════════════════════════════════════════════════════════
 *  下拉菜单
 * ═══════════════════════════════════════════════════════════ */
#[derive(Clone, Copy)]
struct Drop { x: i32, y: i32, w: i32, h: i32 }

fn drop_geom(g: &Geo, m: i32) -> Drop {
    let (xs, _ws) = bar_titles(g);
    let items = menu_items(m);
    let mut lw = 0i32;
    let mut h = DD_PAD * 2;
    for it in items.iter() {
        if it.act == A_NONE {
            h += SEP_H;
        } else {
            h += MI_H;
            let w = unsafe { txt_w(it.label, 1) };
            if w > lw { lw = w; }
        }
    }
    let w = lw + 34;
    let mi = if m >= 0 && m < 4 { m as usize } else { 0 };
    let mut x = xs[mi] - 12;
    if x < 6 { x = 6; }
    Drop { x, y: g.mb + 4, w, h }
}

/* 返回鼠标点到的可点项序号; 没点中返回 -1 */
fn menu_item_at(g: &Geo, m: i32, x: i32, y: i32) -> i32 {
    let dr = drop_geom(g, m);
    if x < dr.x + 5 || x >= dr.x + dr.w - 5 {
        return -1;
    }
    let items = menu_items(m);
    let mut cy = dr.y + DD_PAD;
    let mut idx = 0i32;
    for it in items.iter() {
        if it.act == A_NONE {
            cy += SEP_H;
        } else {
            if y >= cy && y < cy + MI_H {
                return idx;
            }
            idx += 1;
            cy += MI_H;
        }
    }
    -1
}

unsafe fn draw_drop(g: &Geo, d: &Desk) {
    let m = d.menu_open;
    if m < 0 || m > 3 { return; }
    let dr = drop_geom(g, m);
    /* 阴影 + 细描边 + 近白面板 */
    blend_rrect(dr.x - 4, dr.y + 3, dr.w + 8, dr.h + 8, 12, 0x040718, 62);
    blend_rrect(dr.x - 1, dr.y - 1, dr.w + 2, dr.h + 2, 11, 0x000000, 30);
    blend_rrect(dr.x, dr.y, dr.w, dr.h, 10, 0xF8F9FD, 244);

    let items = menu_items(m);
    let mut cy = dr.y + DD_PAD;
    let mut idx = 0i32;
    for it in items.iter() {
        if it.act == A_NONE {
            blend(dr.x + 12, cy + SEP_H / 2, dr.w - 24, 1, 0x000000, 26);
            cy += SEP_H;
        } else {
            let hov = d.hover_item == idx;
            if hov {
                blend_rrect(dr.x + 5, cy, dr.w - 10, MI_H, 6, ACCENT, 235);
            }
            let col = if hov { WHITE } else { INK };
            txt(dr.x + 15, cy + (MI_H - 16) / 2, it.label, 1, col);
            idx += 1;
            cy += MI_H;
        }
    }
}

unsafe fn restore_drop(g: &Geo, dr: &Drop) {
    paint_wall_rect(g, dr.x - 8, dr.y - 6, dr.w + 16, dr.h + 20);
}

unsafe fn redraw_drop(g: &Geo, d: &Desk) {
    if d.menu_open < 0 { return; }
    let dr = drop_geom(g, d.menu_open);
    restore_drop(g, &dr);
    draw_drop(g, d);
}

unsafe fn open_menu(g: &Geo, d: &mut Desk, j: i32) {
    wjz_ui_dbg(0x40);
    d.menu_open = j;
    d.hover_item = -1;
    let ck = read_clock();
    paint_menubar(g, d, &ck);
    draw_drop(g, d);
    wjz_ui_dbg(0x41);
}

unsafe fn switch_menu(g: &Geo, d: &mut Desk, j: i32) {
    let old = d.menu_open;
    if old >= 0 && old <= 3 {
        let dr = drop_geom(g, old);
        restore_drop(g, &dr);
    }
    d.menu_open = j;
    d.hover_item = -1;
    let ck = read_clock();
    paint_menubar(g, d, &ck);
    draw_drop(g, d);
}

unsafe fn close_menu(g: &Geo, d: &mut Desk) {
    let m = d.menu_open;
    if m < 0 { return; }
    let dr = drop_geom(g, m);
    d.menu_open = -1;
    d.hover_item = -1;
    restore_drop(g, &dr);
    let ck = read_clock();
    paint_menubar(g, d, &ck);
}

/* ═══════════════════════════════════════════════════════════
 *  桌面右键菜单
 * ═══════════════════════════════════════════════════════════ */
fn ctx_geom(g: &Geo, d: &Desk) -> Drop {
    let mut lw = 0i32;
    let mut h = DD_PAD * 2;
    for it in MENU_CTX.iter() {
        if it.act == A_NONE {
            h += SEP_H;
        } else {
            h += MI_H;
            let w = unsafe { txt_w(it.label, 1) };
            if w > lw { lw = w; }
        }
    }
    let w = lw + 34;
    let mut x = d.ctx_x - 4;
    if x + w > g.w - 6 { x = g.w - 6 - w; }
    if x < 6 { x = 6; }
    let mut y = d.ctx_y - 4;
    if y + h > g.h - 6 { y = g.h - 6 - h; }
    if y < g.mb + 4 { y = g.mb + 4; }
    Drop { x, y, w, h }
}

fn ctx_item_at(g: &Geo, d: &Desk, x: i32, y: i32) -> i32 {
    let dr = ctx_geom(g, d);
    if x < dr.x + 5 || x >= dr.x + dr.w - 5 { return -1; }
    let mut cy = dr.y + DD_PAD;
    let mut idx = 0i32;
    for it in MENU_CTX.iter() {
        if it.act == A_NONE {
            cy += SEP_H;
        } else {
            if y >= cy && y < cy + MI_H { return idx; }
            idx += 1;
            cy += MI_H;
        }
    }
    -1
}

/* 只恢复一块矩形: 壁纸重画后, 把压在这块里的桌面图标 / Dock / 菜单栏补回来 */
unsafe fn restore_region(g: &Geo, d: &Desk, rx: i32, ry: i32, rw: i32, rh: i32) {
    paint_wall_rect(g, rx, ry, rw, rh);
    let mut i = 0usize;
    while i < NDI {
        let (tx, ty) = di_pos(g, i as i32);
        if rects_overlap(rx, ry, rw, rh, tx - 16, ty - 14, DI_TILE + 32, DI_TILE + 62) {
            draw_desktop_icon(g, d, i);
        }
        i += 1;
    }
    let dry = g.dock_y - 60;
    if rects_overlap(rx, ry, rw, rh, g.dock_x - 34, dry, g.dock_w + 68, g.h - dry) {
        draw_dock_body(g, d);
    }
    if ry < g.mb {
        let ck = read_clock();
        paint_menubar(g, d, &ck);
    }
}

unsafe fn draw_ctx_menu(g: &Geo, d: &Desk) {
    if !d.ctx_open { return; }
    let dr = ctx_geom(g, d);
    blend_rrect(dr.x - 4, dr.y + 3, dr.w + 8, dr.h + 8, 12, 0x040718, 62);
    blend_rrect(dr.x - 1, dr.y - 1, dr.w + 2, dr.h + 2, 11, 0x000000, 30);
    blend_rrect(dr.x, dr.y, dr.w, dr.h, 10, 0xF8F9FD, 244);

    let mut cy = dr.y + DD_PAD;
    let mut idx = 0i32;
    for it in MENU_CTX.iter() {
        if it.act == A_NONE {
            blend(dr.x + 12, cy + SEP_H / 2, dr.w - 24, 1, 0x000000, 26);
            cy += SEP_H;
        } else {
            let hov = d.ctx_hover == idx;
            if hov {
                blend_rrect(dr.x + 5, cy, dr.w - 10, MI_H, 6, ACCENT, 235);
            }
            let col = if hov { WHITE } else { INK };
            txt(dr.x + 15, cy + (MI_H - 16) / 2, it.label, 1, col);
            idx += 1;
            cy += MI_H;
        }
    }
}

unsafe fn restore_ctx(g: &Geo, d: &Desk) {
    let dr = ctx_geom(g, d);
    restore_region(g, d, dr.x - 8, dr.y - 6, dr.w + 16, dr.h + 20);
}

unsafe fn redraw_ctx(g: &Geo, d: &Desk) {
    if !d.ctx_open { return; }
    restore_ctx(g, d);
    draw_ctx_menu(g, d);
}

unsafe fn open_ctx(g: &Geo, d: &mut Desk, x: i32, y: i32) {
    d.ctx_open = true;
    d.ctx_x = x;
    d.ctx_y = y;
    d.ctx_hover = -1;
    draw_ctx_menu(g, d);
}

unsafe fn close_ctx(g: &Geo, d: &mut Desk) {
    if !d.ctx_open { return; }
    restore_ctx(g, d);
    d.ctx_open = false;
    d.ctx_hover = -1;
}

/* ═══════════════════════════════════════════════════════════
 *  窗口（关于本机 / 键盘快捷键）
 * ═══════════════════════════════════════════════════════════ */
fn win_rect(g: &Geo, kind: i32) -> (i32, i32, i32, i32) {
    let ww = imin(g.w - 80, 440);
    let mut wh = if kind == WIN_ABOUT { 356 } else { 384 };
    let maxh = g.h - g.mb - 140;
    if wh > maxh {
        wh = if maxh < 220 { 220 } else { maxh };
    }
    let x = (g.w - ww) / 2;
    let mut y = (g.h - wh) / 2 - 24;
    if y < g.mb + 14 { y = g.mb + 14; }
    (x, y, ww, wh)
}

unsafe fn draw_window_frame(x: i32, y: i32, ww: i32, wh: i32, title: &[u8]) {
    /* 投影两层 */
    blend_rrect(x - 10, y + 10, ww + 20, wh + 12, 22, 0x02040E, 55);
    blend_rrect(x - 4, y + 5, ww + 8, wh + 10, 18, 0x02040E, 55);
    /* 1px 亮边 + 浅色卡片 */
    blend_rrect(x - 1, y - 1, ww + 2, wh + 2, 15, WHITE, 115);
    rrect_grad(x, y, ww, wh, 14, 0xFDFDFF, 0xF0F1F7);
    /* 标题栏分隔线 */
    blend(x + 1, y + 35, ww - 2, 1, 0x000000, 24);
    /* 交通灯 */
    disc(x + 22, y + 18, 6, 0xFF5F57);
    disc(x + 42, y + 18, 6, 0xFFBD2E);
    disc(x + 62, y + 18, 6, 0x28C840);
    /* 标题居中 */
    let tw = txt_w(title, 1);
    txt_b(x + (ww - tw) / 2, y + 10, title, 1, 0x2A2C33);
}

unsafe fn info_row(mid: i32, ry: i32, label: &[u8], val: *const u8) {
    let lw = txt_w(label, 1);
    txt(mid - 14 - lw, ry, label, 1, SUBINK);
    txt_p(mid + 14, ry, val, 1, VALINK);
}

unsafe fn draw_about(g: &Geo, clock: &Clock) {
    let (x, y, ww, wh) = win_rect(g, WIN_ABOUT);
    draw_window_frame(x, y, ww, wh, T_ABOUT);
    let cx = x + ww / 2;

    /* 品牌图标 64x64 */
    let lx = cx - 32;
    let ly = y + 50;
    blend_rrect(lx + 3, ly + 5, 64, 64, 16, 0x050818, 70);
    rrect_grad(lx, ly, 64, 64, 16, 0x4EA6FF, 0x6A54F2);
    blend_rrect(lx + 5, ly + 2, 54, 12, 6, WHITE, 40);
    let gw = txt_w(b"WJZ\0", 2);
    txt(lx + (64 - gw) / 2 + 1, ly + 18, b"WJZ\0", 2, mix(0x4A3BC0, 0x000000, 1, 3));
    txt(lx + (64 - gw) / 2, ly + 16, b"WJZ\0", 2, WHITE);

    /* 系统名 */
    let tw = txt_w(T_BRAND, 2);
    txt_b(cx - tw / 2, y + 128, T_BRAND, 2, INK);

    /* 版本行 */
    let mut vb = SBuf::new();
    vb.s("版本 ".as_bytes());
    vb.s(cstr_bytes(wjz_desk_version()));
    vb.s(" · 微内核".as_bytes());
    let vw = vb.tw();
    txt_p(cx - vw / 2, y + 170, vb.p(), 1, SUBINK);

    /* 信息表 */
    let mut ry = y + 200;
    info_row(cx, ry, "处理器\0".as_bytes(), b"x86_64\0".as_ptr());

    let mut res = SBuf::new();
    res.i(g.w, 0);
    res.s(" × ".as_bytes());
    res.i(g.h, 0);
    ry += 23;
    info_row(cx, ry, "图形\0".as_bytes(), res.p());

    ry += 23;
    let net_on = wjz_net_ready() != 0;
    let net_ptr = if net_on { T_NET_ON.as_ptr() } else { T_NET_OFF.as_ptr() };
    info_row(cx, ry, "网络\0".as_bytes(), net_ptr);

    ry += 23;
    let mut tzb = SBuf::new();
    tzb.s(b"UTC");
    if clock.tz >= 0 { tzb.s(b"+"); }
    tzb.i(clock.tz, 0);
    info_row(cx, ry, "时区\0".as_bytes(), tzb.p());

    ry += 23;
    let user = cstr_bytes(wjz_desk_user());
    if user.is_empty() {
        info_row(cx, ry, "用户\0".as_bytes(), T_GUEST.as_ptr());
    } else {
        info_row(cx, ry, "用户\0".as_bytes(), user.as_ptr());
    }

    /* 底部操作提示 */
    let hw = txt_w(T_CLOSE_HINT, 1);
    txt(cx - hw / 2, y + wh - 26, T_CLOSE_HINT, 1, 0x8A8F9A);
}

unsafe fn draw_keys(g: &Geo) {
    let (x, y, ww, wh) = win_rect(g, WIN_KEYS);
    draw_window_frame(x, y, ww, wh, T_KEYS);
    const ROWS: [(&[u8], &[u8]); 11] = [
        ("← →\0".as_bytes(), "桌面切换选中的应用\0".as_bytes()),
        ("Tab\0".as_bytes(), "打开 / 关闭台前调度\0".as_bytes()),
        ("Enter / 空格\0".as_bytes(), "打开选中的应用，调度中切到前台\0".as_bytes()),
        ("1 2 … 7\0".as_bytes(), "直接选中 6 个应用或调度器\0".as_bytes()),
        ("Esc\0".as_bytes(), "关闭菜单/窗口；应用内回桌面\0".as_bytes()),
        ("底部上滑\0".as_bytes(), "点 Home 条回桌面，上滑开台前调度\0".as_bytes()),
        ("调度卡片上滑\0".as_bytes(), "关闭（彻底退出）该应用\0".as_bytes()),
        ("鼠标左键\0".as_bytes(), "点图标、Dock、菜单、卡片和按钮\0".as_bytes()),
        ("鼠标右键\0".as_bytes(), "桌面弹菜单；应用里打开台前调度\0".as_bytes()),
        ("鼠标中键\0".as_bytes(), "点图标启动，调度里关闭选中卡片\0".as_bytes()),
        ("滚轮\0".as_bytes(), "桌面切换选中应用，调度里翻卡片\0".as_bytes()),
    ];
    let mut ry = y + 54;
    let mut i = 0usize;
    while i < ROWS.len() {
        let (k, desc) = ROWS[i];
        txt(x + 44, ry, k, 1, 0x24262E);
        txt(x + 186, ry, desc, 1, SUBINK);
        ry += 27;
        i += 1;
    }
    let hw = txt_w(T_CLOSE_HINT, 1);
    txt(x + (ww - hw) / 2, y + wh - 26, T_CLOSE_HINT, 1, 0x8A8F9A);
}

unsafe fn open_window(g: &Geo, d: &mut Desk, kind: i32) {
    if d.ctx_open {
        close_ctx(g, d);
    }
    if d.menu_open >= 0 {
        close_menu(g, d);
    }
    d.win = kind;
    let ck = read_clock();
    cur_hide();
    if kind == WIN_ABOUT {
        draw_about(g, &ck);
    } else {
        draw_keys(g);
    }
    cur_show();
}

unsafe fn close_window(g: &Geo, d: &mut Desk) {
    let kind = d.win;
    if kind == WIN_NONE { return; }
    let (x, y, ww, wh) = win_rect(g, kind);
    d.win = WIN_NONE;
    let rx = x - 18;
    let ry = y - 14;
    let rw = ww + 36;
    let rh = wh + 44;
    paint_wall_rect(g, rx, ry, rw, rh);
    /* 布局上窗口不压桌面图标 / Dock，但保险起见把相交的重画一遍 */
    let mut i = 0usize;
    while i < NDI {
        let (tx, ty) = di_pos(g, i as i32);
        if rects_overlap(rx, ry, rw, rh, tx - 16, ty - 14, DI_TILE + 32, DI_TILE + 62) {
            draw_desktop_icon(g, d, i);
        }
        i += 1;
    }
    let dry = g.dock_y - 60;
    if rects_overlap(rx, ry, rw, rh, g.dock_x - 32, dry, g.dock_w + 64, g.h - dry) {
        draw_dock_body(g, d);
    }
    let ck = read_clock();
    paint_menubar(g, d, &ck);
}

/* ═══════════════════════════════════════════════════════════
 *  原生应用：文件 / 备忘录 / 计算器（全部跑在桌面进程内，可被前台调度挂起/恢复）
 * ═══════════════════════════════════════════════════════════ */
const APPBAR_H: i32 = 46;

static mut FILES_PATH: [u8; 96] = [0; 96];
static mut FILES_INIT: bool = false;

#[derive(Clone, Copy)]
struct FEnt {
    name: [u8; 40],
    is_dir: bool,
    is_elf: bool,
}
const FENT_EMPTY: FEnt = FEnt { name: [0; 40], is_dir: false, is_elf: false };
static mut FENTS: [FEnt; 40] = [FENT_EMPTY; 40];

static mut NOTE_BUF: [u8; 2048] = [0; 2048];
static mut NOTE_LEN: usize = 0;
static mut NOTE_READY: bool = false;
static mut LINE_BUF: [u8; 512] = [0; 512];
static mut WRAP_LINES: [(usize, usize); 128] = [(0, 0); 128];

fn zlen_buf(b: &[u8]) -> usize {
    let mut n = 0usize;
    while n < b.len() && b[n] != 0 { n += 1; }
    n
}

fn put_msg(dst: &mut [u8], s: &[u8]) {
    if dst.is_empty() { return; }
    let n = if s.len() >= dst.len() { dst.len() - 1 } else { s.len() };
    dst[..n].copy_from_slice(&s[..n]);
    dst[n] = 0;
}

unsafe fn clock_hm(c: &Clock, out: &mut [u8; 16]) {
    out[0] = b'0' + ((c.hh / 10) % 10) as u8;
    out[1] = b'0' + (c.hh % 10) as u8;
    out[2] = b':';
    out[3] = b'0' + ((c.mi / 10) % 10) as u8;
    out[4] = b'0' + (c.mi % 10) as u8;
    out[5] = 0;
}

unsafe fn draw_home_indicator(g: &Geo, dark: bool) {
    let w = 134;
    let x = (g.w - w) / 2;
    let y = g.h - 9;
    if dark {
        blend_rrect(x, y, w, 5, 2, WHITE, 215);
    } else {
        blend_rrect(x, y, w, 5, 2, 0x1A1D26, 105);
    }
}

/* 应用统一顶栏：左「< 桌面」、居中「···」台前调度按钮、右侧时间 */
unsafe fn draw_appbar(g: &Geo, title: &[u8], dark: bool, clock: &Clock, save_btn: bool) {
    let bar = if dark { 0x191C24 } else { 0xF7F8FC };
    let fg = if dark { WHITE } else { INK };
    let sub = if dark { 0xAEB7CB } else { 0x5B6070 };
    fill(0, 0, g.w, APPBAR_H, bar);
    fill(0, APPBAR_H - 1, g.w, 1, if dark { 0x2B3040 } else { 0xD9DEE9 });

    /* 返回桌面 */
    let pill = if dark { 0x262B38 } else { 0xE5E9F2 };
    rrect_grad(12, 9, 82, 28, 9, pill, pill);
    txt(22, 15, b"< \0", 1, sub);
    txt(39, 15, T_HOME, 1, fg);

    /* 标题 */
    txt(108, 7, title, 2, fg);

    /* 台前调度按钮 ··· */
    let px = (g.w - 64) / 2;
    let pbg = if dark { 0x2A3040 } else { 0xDDE3EE };
    rrect_grad(px, 11, 64, 24, 12, pbg, pbg);
    let dotc = if dark { 0xDDE6FF } else { 0x343A4A };
    disc(px + 21, 23, 3, dotc);
    disc(px + 32, 23, 3, dotc);
    disc(px + 43, 23, 3, dotc);

    /* 保存按钮（备忘录） */
    if save_btn {
        let sx = g.w - 158;
        rrect_grad(sx, 9, 68, 28, 9, 0xFFB63C, 0xE88E08);
        let tw = txt_w(T_SAVE, 1);
        txt(sx + (68 - tw) / 2, 15, T_SAVE, 1, WHITE);
    }

    /* 时间 */
    let mut hm = [0u8; 16];
    clock_hm(clock, &mut hm);
    let hw = txt_w(&hm, 1);
    txt(g.w - 18 - hw, 15, &hm, 1, sub);
}

/* ── 文件 ─────────────────────────────────────────────────── */
unsafe fn files_path_ptr() -> *const u8 { FILES_PATH.as_ptr() }

unsafe fn files_load(d: &mut Desk) {
    let mut n = 0usize;
    /* 非根目录时第一项放上级目录 */
    if zlen_buf(&FILES_PATH) > 1 {
        let mut nm = [0u8; 40];
        nm[0] = b'.'; nm[1] = b'.';
        FENTS[n] = FEnt { name: nm, is_dir: true, is_elf: false };
        n += 1;
    }
    let mut idx = 0i32;
    while n < FENTS.len() - 1 && idx < 256 {
        let mut nm = [0u8; 40];
        let mut is_dir = 0i32;
        let rc = wjz_ui_vfs_listdir(files_path_ptr(), idx, nm.as_mut_ptr(), 40, &mut is_dir);
        if rc != 0 { break; }
        idx += 1;
        if nm[0] == 0 { continue; }
        let nl = zlen_buf(&nm);
        let mut is_elf = false;
        if nl >= 4 {
            is_elf = nm[nl - 4] == b'.' && nm[nl - 3] == b'e' && nm[nl - 2] == b'l' && nm[nl - 1] == b'f';
        }
        FENTS[n] = FEnt { name: nm, is_dir: is_dir == 1, is_elf };
        n += 1;
    }
    /* 目录排前面，再按名字排序（插入排序，n 很小） */
    let mut i = 1usize;
    while i < n {
        let key = FENTS[i];
        let mut j = i;
        while j > 0 {
            let a = FENTS[j - 1];
            let mut swap = false;
            if a.is_dir != key.is_dir {
                swap = !a.is_dir && key.is_dir;
            } else if a.name[0] == b'.' && a.name[1] == b'.' {
                swap = false;
            } else if key.name[0] == b'.' && key.name[1] == b'.' {
                swap = true;
            } else {
                let mut k = 0usize;
                while k < 39 {
                    let ca = a.name[k];
                    let cb = key.name[k];
                    if ca != cb { swap = cb < ca; break; }
                    if ca == 0 { break; }
                    k += 1;
                }
            }
            if !swap { break; }
            FENTS[j] = FENTS[j - 1];
            j -= 1;
        }
        FENTS[j] = key;
        i += 1;
    }
    d.files_n = n as i32;
    if d.files_sel >= d.files_n { d.files_sel = d.files_n - 1; }
    if d.files_sel < 0 { d.files_sel = 0; }
    d.files_scroll = 0;
}

unsafe fn files_go_parent(d: &mut Desk) -> bool {
    let mut n = zlen_buf(&FILES_PATH);
    if n <= 1 { return false; }
    while n > 1 && FILES_PATH[n - 1] != b'/' { n -= 1; }
    if n > 1 { n -= 1; }
    FILES_PATH[n] = 0;
    files_load(d);
    true
}

unsafe fn files_set_path(d: &mut Desk, p: &[u8]) {
    put_msg(&mut FILES_PATH, p);
    d.files_sel = 0;
    d.files_scroll = 0;
    d.files_msg[0] = 0;
    files_load(d);
}

unsafe fn files_append_path(d: &mut Desk, name: &[u8]) {
    let mut cur = zlen_buf(&FILES_PATH);
    if cur > 1 && cur + 1 < FILES_PATH.len() {
        FILES_PATH[cur] = b'/'; cur += 1;
    }
    let mut k = 0usize;
    while k < name.len() && name[k] != 0 && cur + 1 < FILES_PATH.len() {
        FILES_PATH[cur] = name[k]; cur += 1; k += 1;
    }
    FILES_PATH[cur] = 0;
    d.files_sel = 0;
    d.files_scroll = 0;
    d.files_msg[0] = 0;
    files_load(d);
}

fn name_is_text(nm: &[u8]) -> bool {
    let n = zlen_buf(nm);
    if n >= 4 {
        let a = nm[n - 4]; let b = nm[n - 3]; let c = nm[n - 2]; let d = nm[n - 1];
        if a == b'.' && b == b't' && c == b'x' && d == b't' { return true; }
        if a == b'.' && b == b'l' && c == b'o' && d == b'g' { return true; }
    }
    if n >= 3 {
        if nm[n - 3] == b'.' && nm[n - 2] == b'm' && nm[n - 1] == b'd' { return true; }
    }
    if n >= 5 {
        if nm[n - 5] == b'.' && nm[n - 4] == b'c' && nm[n - 3] == b'o' && nm[n - 2] == b'n' && nm[n - 1] == b'f' { return true; }
    }
    false
}

unsafe fn files_open_selected(d: &mut Desk, goto_note: &mut bool) {
    if d.files_sel < 0 || d.files_sel >= d.files_n { return; }
    let ent = FENTS[d.files_sel as usize];
    if ent.name[0] == b'.' && ent.name[1] == b'.' {
        files_go_parent(d);
        return;
    }
    if ent.is_dir {
        files_append_path(d, &ent.name);
        return;
    }
    /* 拼完整路径到 files_msg 临时当路径缓冲 */
    let mut full = [0u8; 128];
    let mut k = 0usize;
    let plen = zlen_buf(&FILES_PATH);
    while k < plen && k < 100 { full[k] = FILES_PATH[k]; k += 1; }
    if k > 1 { full[k] = b'/'; k += 1; }
    let mut j = 0usize;
    while j < 40 && ent.name[j] != 0 && k < 126 { full[k] = ent.name[j]; k += 1; j += 1; }
    full[k] = 0;

    if name_is_text(&ent.name) {
        let mut n = 0i32;
        let rc = wjz_load_file(full.as_ptr(), NOTE_BUF.as_mut_ptr(), 2047, &mut n);
        if rc == 0 && n > 0 {
            NOTE_LEN = n as usize;
            NOTE_READY = true;
            d.note_dirty = false;
            d.note_status_t = 0;
            put_msg(&mut d.note_status, "已从文件打开\0".as_bytes());
            *goto_note = true;
        } else {
            put_msg(&mut d.files_msg, "打开失败: 文件为空或不可读\0".as_bytes());
        }
    } else if ent.is_elf {
        put_msg(&mut d.files_msg, "ELF 程序 — 可在终端运行\0".as_bytes());
    } else {
        /* 非文本：显示文件名 */
        put_msg(&mut d.files_msg, &full);
    }
}

unsafe fn paint_files(g: &Geo, d: &mut Desk, clock: &Clock) {
    let w = g.w; let h = g.h;
    fill(0, 0, w, h, 0xF1F4FA);
    fill(0, APPBAR_H, 188, h - APPBAR_H, 0xE7ECF5);
    fill(188, APPBAR_H, 1, h - APPBAR_H, 0xD5DCE9);
    draw_appbar(g, "文件\0".as_bytes(), false, clock, false);

    /* 侧边栏地点 */
    const PLACES: [(&[u8], &[u8]); 6] = [
        ("主目录\0".as_bytes(), "/\0".as_bytes()),
        ("磁盘\0".as_bytes(), "/mnt\0".as_bytes()),
        ("已装应用\0".as_bytes(), "/mnt/apps\0".as_bytes()),
        ("临时目录\0".as_bytes(), "/tmp\0".as_bytes()),
        ("系统配置\0".as_bytes(), "/etc\0".as_bytes()),
        ("软件包\0".as_bytes(), "/pkg\0".as_bytes()),
    ];
    let mut i = 0usize;
    while i < PLACES.len() {
        let (label, path) = PLACES[i];
        let y = APPBAR_H + 18 + i as i32 * 38;
        let plen = zlen_buf(path);
        let cur = FILES_PATH[..plen] == path[..plen] && FILES_PATH[plen] == 0;
        if cur {
            rrect_grad(10, y, 168, 32, 9, 0xCFE0FF, 0xBFD5FF);
        }
        txt(24, y + 8, label, 1, if cur { 0x1248B8 } else { 0x3A4052 });
        i += 1;
    }
    let sy = h - 292;
    txt(18, sy, "位置\0".as_bytes(), 1, 0x7A8298);
    txt(18, sy + 22, T_HOME, 1, 0x3A4052);
    txt(18, sy + 46, "本应用为只读浏览，支持打开\0".as_bytes(), 1, 0x7A8298);
    txt(18, sy + 68, "txt / md / conf / log 到备忘录\0".as_bytes(), 1, 0x7A8298);

    /* 主区域顶: 路径 + 计数 */
    let px = 212; let py = APPBAR_H + 15;
    let pl = zlen_buf(&FILES_PATH);
    let pstr = core::slice::from_raw_parts(FILES_PATH.as_ptr(), pl);
    txt(px, py, pstr, 1, INK);

    /* 条目列表 */
    let list_y = APPBAR_H + 48;
    let row_h = 40;
    let bottom_reserve = 46;
    let mut visible = (h - list_y - bottom_reserve) / row_h;
    if visible < 1 { visible = 1; }
    let max_scroll = if d.files_n > visible { d.files_n - visible } else { 0 };
    if d.files_scroll > max_scroll { d.files_scroll = max_scroll; }
    if d.files_scroll < 0 { d.files_scroll = 0; }
    let mut r = 0i32;
    while r < visible && d.files_scroll + r < d.files_n {
        let idx = (d.files_scroll + r) as usize;
        let ent = FENTS[idx];
        let y = list_y + r * row_h;
        let sel = d.files_sel == d.files_scroll + r;
        if sel {
            rrect_grad(208, y + 2, w - 232, row_h - 4, 9, 0xDCE8FF, 0xD3E1FF);
        }
        /* 小图标 */
        let (c1, c2, tag) = if ent.name[0] == b'.' && ent.name[1] == b'.' {
            (0xC9D1E0, 0x98A3B8, "上级\0".as_bytes())
        } else if ent.is_dir {
            (0x61C8FF, 0x2478E8, "目录\0".as_bytes())
        } else if ent.is_elf {
            (0xB69BFF, 0x6A45D8, "程序\0".as_bytes())
        } else if name_is_text(&ent.name) {
            (0xFFD36A, 0xEE9A16, "文本\0".as_bytes())
        } else {
            (0xC4CBDA, 0x8B95AA, "文件\0".as_bytes())
        };
        rrect_grad(222, y + 8, 24, 24, 6, c1, c2);
        txt(228, y + 12, if ent.is_dir { "目\0".as_bytes() } else { "文\0".as_bytes() }, 1, WHITE);
        let nl = zlen_buf(&ent.name);
        let nm = core::slice::from_raw_parts(ent.name.as_ptr(), nl);
        txt(258, y + 12, nm, 1, INK);
        let tw = txt_w(tag, 1);
        txt(w - 30 - tw, y + 12, tag, 1, SUBINK);
        r += 1;
    }
    if d.files_n == 0 {
        txt(px, list_y + 10, "这个目录是空的\0".as_bytes(), 1, SUBINK);
    }

    /* 滚动条 */
    if d.files_n > visible {
        let track_y = list_y; let track_h = visible * row_h;
        fill(w - 14, track_y, 5, track_h, 0xD7DEEA);
        let th = track_h * visible / d.files_n;
        let ty = track_y + (track_h - th) * d.files_scroll / if max_scroll > 0 { max_scroll } else { 1 };
        rrect_grad(w - 14, ty, 5, th, 2, 0xA7B3C7, 0x8E9BB3);
    }

    /* 底部提示 */
    fill(188, h - 34, w - 188, 34, 0xF8FAFE);
    fill(188, h - 34, w - 188, 1, 0xD9E0EC);
    if d.files_msg[0] != 0 {
        let ml = zlen_buf(&d.files_msg);
        let ms = core::slice::from_raw_parts(d.files_msg.as_ptr(), ml);
        txt(212, h - 23, ms, 1, 0x1248B8);
    } else {
        txt(212, h - 23, "↑↓ 选择   Enter/左键 打开   Backspace 返回上级   Tab 台前调度\0".as_bytes(), 1, SUBINK);
    }
    draw_home_indicator(g, false);
}

unsafe fn files_click(g: &Geo, d: &mut Desk, x: i32, y: i32, goto_note: &mut bool) {
    /* 侧边栏 */
    if x < 188 && y >= APPBAR_H {
        const PLACES: [&[u8]; 6] = [b"/\0", b"/mnt\0", b"/mnt/apps\0", b"/tmp\0", b"/etc\0", b"/pkg\0"];
        let i = (y - APPBAR_H - 18) / 38;
        if i >= 0 && i < 6 && y >= APPBAR_H + 18 {
            let p = PLACES[i as usize];
            let pl = zlen_buf(p);
            files_set_path(d, &p[..pl]);
        }
        return;
    }
    let list_y = APPBAR_H + 48;
    let row_h = 40;
    if y >= list_y && x >= 208 {
        let r = (y - list_y) / row_h;
        let idx = d.files_scroll + r;
        if idx >= 0 && idx < d.files_n {
            d.files_sel = idx;
            files_open_selected(d, goto_note);
        }
    }
}

unsafe fn files_key(g: &Geo, d: &mut Desk, ch: i32, goto_note: &mut bool) {
    let _ = g;
    if d.files_n <= 0 { return; }
    let list_y = APPBAR_H + 48;
    let mut visible = (SH - list_y - 46) / 40;
    if visible < 1 { visible = 1; }
    if ch == 0x81 || ch == 0x82 {
        let dir = if ch == 0x81 { -1 } else { 1 };
        let mut s = d.files_sel + dir;
        if s < 0 { s = d.files_n - 1; }
        if s >= d.files_n { s = 0; }
        d.files_sel = s;
        if d.files_sel < d.files_scroll { d.files_scroll = d.files_sel; }
        if d.files_sel >= d.files_scroll + visible { d.files_scroll = d.files_sel - visible + 1; }
    } else if ch == '\r' as i32 || ch == '\n' as i32 || ch == 32 {
        files_open_selected(d, goto_note);
    } else if ch == 127 || ch == 8 {
        files_go_parent(d);
    } else if ch == 'r' as i32 || ch == 'R' as i32 {
        files_load(d);
    }
}

/* ── 备忘录 ───────────────────────────────────────────────── */
unsafe fn note_path_ptr() -> *const u8 {
    if wjz_ext2_ready() != 0 { b"/mnt/notes.txt\0".as_ptr() } else { b"/tmp/notes.txt\0".as_ptr() }
}

unsafe fn note_init(d: &mut Desk) {
    if NOTE_READY { return; }
    let mut n = 0i32;
    let rc = wjz_load_file(note_path_ptr(), NOTE_BUF.as_mut_ptr(), 2047, &mut n);
    if rc == 0 && n > 0 {
        NOTE_LEN = n as usize;
    } else {
        let sample = "WJZOS 备忘录\n\n- 前台调度：一个应用在前台运行，其他应用自动挂起\n- 点顶部 ··· 或按 Tab 打开台前调度\n- 点右上角保存，重启后还在\n\n在这里输入…\n";
        let sb = sample.as_bytes();
        let mut k = 0usize;
        while k < sb.len() && k < 2000 { NOTE_BUF[k] = sb[k]; k += 1; }
        NOTE_LEN = k;
    }
    NOTE_READY = true;
    d.note_dirty = false;
    put_msg(&mut d.note_status, "编辑中 · 点保存写入磁盘\0".as_bytes());
    d.note_status_t = 0;
}

unsafe fn note_save(d: &mut Desk) {
    let rc = wjz_save_file(note_path_ptr(), NOTE_BUF.as_ptr(), NOTE_LEN as i32);
    if rc == 0 {
        d.note_dirty = false;
        if wjz_ext2_ready() != 0 {
            put_msg(&mut d.note_status, "已保存到 /mnt/notes.txt\0".as_bytes());
        } else {
            put_msg(&mut d.note_status, "已保存到 /tmp/notes.txt（无磁盘）\0".as_bytes());
        }
    } else {
        put_msg(&mut d.note_status, "保存失败：没有可写磁盘\0".as_bytes());
    }
    d.note_status_t = wjz_ui_now_ms();
}

unsafe fn note_open_external(path: *const u8, d: &mut Desk) {
    let mut n = 0i32;
    let rc = wjz_load_file(path, NOTE_BUF.as_mut_ptr(), 2047, &mut n);
    if rc == 0 && n > 0 {
        NOTE_LEN = n as usize;
        d.note_dirty = false;
        put_msg(&mut d.note_status, "已打开文件\0".as_bytes());
    } else {
        NOTE_LEN = 0;
        put_msg(&mut d.note_status, "文件为空或无法读取\0".as_bytes());
    }
    NOTE_READY = true;
    d.note_status_t = wjz_ui_now_ms();
}

/* 把文本按宽度折行，返回行数；每一行是 NOTE_BUF 的 (start,end) */
unsafe fn wrap_text(text: &[u8], maxw: i32, out: &mut [(usize, usize); 128]) -> usize {
    let mut nlines = 0usize;
    let mut ls = 0usize;
    let len = text.len();
    while ls <= len && nlines < out.len() {
        let mut cur_end = ls;
        let mut i = ls;
        while i < len && text[i] != b'\n' {
            let mut ce = i + 1;
            if text[i] & 0xE0 == 0xC0 { ce = i + 2; }
            else if text[i] & 0xF0 == 0xE0 { ce = i + 3; }
            else if text[i] & 0xF8 == 0xF0 { ce = i + 4; }
            if ce > len { ce = len; }
            let seg = ce - ls;
            let mut k = 0usize;
            while k < seg && k < LINE_BUF.len() - 1 { LINE_BUF[k] = text[ls + k]; k += 1; }
            LINE_BUF[k] = 0;
            let w = wjz_ui_text_w(LINE_BUF.as_ptr(), 1);
            if w > maxw && cur_end > ls { break; }
            cur_end = ce;
            i = ce;
        }
        out[nlines] = (ls, cur_end);
        nlines += 1;
        if i < len && text[i] == b'\n' {
            ls = i + 1;
        } else {
            break;
        }
    }
    nlines
}

unsafe fn paint_notes(g: &Geo, d: &Desk, clock: &Clock) {
    let w = g.w; let h = g.h;
    fill(0, 0, w, h, 0xFDFAF0);
    draw_appbar(g, "备忘录\0".as_bytes(), false, clock, true);
    /* 纸张装饰边 */
    fill(0, APPBAR_H, 36, h - APPBAR_H, 0xFFF6DC);
    fill(36, APPBAR_H, 1, h - APPBAR_H, 0xF0E2BC);

    let text = core::slice::from_raw_parts(NOTE_BUF.as_ptr(), NOTE_LEN);
    let x0 = 74; let maxw = w - x0 - 54;
    let y0 = APPBAR_H + 22;
    let lineh = 27;
    let status_h = 34;
    let maxlines = ((h - y0 - status_h - 18) / lineh) as usize;
    let nl = wrap_text(text, maxw, &mut WRAP_LINES);
    let start_line = if nl > maxlines { nl - maxlines } else { 0 };
    let mut ln = start_line;
    let mut last_x = x0;
    let mut last_y = y0;
    while ln < nl {
        let (a, b) = WRAP_LINES[ln];
        let seg = b - a;
        let mut k = 0usize;
        while k < seg && k < LINE_BUF.len() - 1 { LINE_BUF[k] = text[a + k]; k += 1; }
        LINE_BUF[k] = 0;
        let y = y0 + (ln - start_line) as i32 * lineh;
        txt_p(x0, y, LINE_BUF.as_ptr(), 1, 0x2C2A2A);
        last_x = x0 + wjz_ui_text_w(LINE_BUF.as_ptr(), 1) + 3;
        last_y = y;
        ln += 1;
    }
    if nl == 0 {
        txt(x0, y0, "开始输入…\0".as_bytes(), 1, 0x9A958A);
        last_x = x0; last_y = y0;
    }
    if last_x + 12 > x0 + maxw { last_x = x0; last_y += lineh; }
    /* 光标 */
    fill(last_x, last_y + 2, 2, 19, 0xE8900A);

    /* 底部状态 */
    fill(0, h - status_h, w, status_h, 0xFBF3DD);
    fill(0, h - status_h, w, 1, 0xEBDCB6);
    let sl = zlen_buf(&d.note_status);
    let ss = core::slice::from_raw_parts(d.note_status.as_ptr(), sl);
    txt(46, h - 23, ss, 1, if d.note_dirty { 0xC06A00 } else { 0x6E6759 });
    let nh = "Enter 换行  Backspace 删除  Tab 调度\0".as_bytes();
    let nhw = txt_w(nh, 1);
    txt(w - nhw - 18, h - 23, nh, 1, 0x8E8674);
    if d.note_status_t != 0 {
        let now = wjz_ui_now_ms();
        if now - d.note_status_t > 4000 && now - d.note_status_t < 100000000 { /* 状态保留，不闪烁 */ }
    }
    draw_home_indicator(g, false);
}

unsafe fn note_key(d: &mut Desk, ch: i32) {
    if ch >= 32 && ch < 127 {
        if NOTE_LEN < NOTE_BUF.len() - 1 {
            NOTE_BUF[NOTE_LEN] = ch as u8;
            NOTE_LEN += 1;
            d.note_dirty = true;
            put_msg(&mut d.note_status, "编辑中 · 点右上角保存\0".as_bytes());
        }
    } else if ch == '\r' as i32 || ch == '\n' as i32 {
        if NOTE_LEN < NOTE_BUF.len() - 1 {
            NOTE_BUF[NOTE_LEN] = b'\n';
            NOTE_LEN += 1;
            d.note_dirty = true;
        }
    } else if ch == 127 || ch == 8 {
        if NOTE_LEN > 0 {
            NOTE_LEN -= 1;
            while NOTE_LEN > 0 && (NOTE_BUF[NOTE_LEN] & 0xC0) == 0x80 {
                NOTE_LEN -= 1;
            }
            d.note_dirty = true;
            put_msg(&mut d.note_status, "编辑中 · 点右上角保存\0".as_bytes());
        }
    }
}

/* ── 计算器 ───────────────────────────────────────────────── */
unsafe fn calc_clear(d: &mut Desk) {
    d.calc_cur = 0;
    d.calc_acc = 0;
    d.calc_op = 0;
    d.calc_fresh = true;
    d.calc_err = false;
}

unsafe fn calc_apply(d: &mut Desk) {
    if d.calc_op == 0 { d.calc_acc = d.calc_cur; return; }
    let a = d.calc_acc; let b = d.calc_cur;
    let r = match d.calc_op {
        b'+' => a.saturating_add(b),
        b'-' => a.saturating_sub(b),
        b'*' => a.saturating_mul(b),
        b'/' => {
            if b == 0 { d.calc_err = true; 0 } else { a / b }
        }
        _ => b,
    };
    d.calc_cur = r;
    d.calc_acc = r;
}

unsafe fn calc_digit(d: &mut Desk, digit: i64) {
    if d.calc_err { calc_clear(d); }
    if d.calc_fresh {
        d.calc_cur = digit;
        d.calc_fresh = false;
    } else if d.calc_cur >= -99999999 && d.calc_cur <= 99999999 {
        d.calc_cur = d.calc_cur * 10 + digit;
    }
}

unsafe fn calc_press(d: &mut Desk, ch: u8) {
    if ch >= b'0' && ch <= b'9' {
        calc_digit(d, (ch - b'0') as i64);
    } else if ch == b'+' || ch == b'-' || ch == b'*' || ch == b'/' {
        if d.calc_err { return; }
        if d.calc_op != 0 && !d.calc_fresh { calc_apply(d); }
        else { d.calc_acc = d.calc_cur; }
        if !d.calc_err {
            d.calc_op = ch;
            d.calc_fresh = true;
        }
    } else if ch == b'=' || ch == b'\r' || ch == b'\n' {
        if d.calc_err { return; }
        if d.calc_op != 0 {
            calc_apply(d);
            d.calc_op = 0;
            d.calc_fresh = true;
        }
    } else if ch == b'c' || ch == b'C' {
        calc_clear(d);
    } else if ch == 127 || ch == 8 {
        if !d.calc_err && !d.calc_fresh {
            d.calc_cur /= 10;
            if d.calc_cur == 0 { d.calc_fresh = true; }
        }
    }
}

fn i64_to_buf(mut v: i64, out: &mut [u8; 24]) -> usize {
    let mut tmp = [0u8; 24];
    let mut k = 0usize;
    let neg = v < 0;
    if neg { if v == i64::MIN { v = i64::MAX; } else { v = -v; } }
    if v == 0 { tmp[0] = b'0'; k = 1; }
    while v > 0 && k < 23 { tmp[k] = b'0' + (v % 10) as u8; v /= 10; k += 1; }
    let mut o = 0usize;
    if neg { out[o] = b'-'; o += 1; }
    while k > 0 { k -= 1; out[o] = tmp[k]; o += 1; }
    out[o] = 0;
    o
}

unsafe fn paint_calc(g: &Geo, d: &Desk, clock: &Clock) {
    let w = g.w; let h = g.h;
    fill(0, 0, w, h, 0x0E1015);
    draw_appbar(g, "计算器\0".as_bytes(), true, clock, false);
    /* 显示区 */
    let mut buf = [0u8; 24];
    if d.calc_err {
        let err = "错误\0".as_bytes();
        let tw = txt_w(err, 3);
        txt_b(w - 50 - tw, 78, err, 3, 0xFF9F0A);
    } else {
        i64_to_buf(d.calc_cur, &mut buf);
        let n = zlen_buf(&buf);
        let sc = if n > 8 { 3 } else { 4 };
        let tw = txt_w(&buf[..n + 1], sc);
        let disp = core::slice::from_raw_parts(buf.as_ptr(), n);
        let _ = disp;
        txt_b(w - 50 - tw, 76, &buf[..n + 1], sc, WHITE);
    }
    /* 运算符小标 */
    if d.calc_op != 0 && !d.calc_err {
        let mut opb = [0u8; 2];
        opb[0] = d.calc_op; opb[1] = 0;
        txt(w - 54, 150, &opb, 1, 0xFF9F0A);
    }

    /* 按钮 4x5 */
    const LABELS: [[&[u8]; 4]; 5] = [
        ["C\0".as_bytes(), "+/-\0".as_bytes(), "%\0".as_bytes(), "/\0".as_bytes()],
        ["7\0".as_bytes(), "8\0".as_bytes(), "9\0".as_bytes(), "*\0".as_bytes()],
        ["4\0".as_bytes(), "5\0".as_bytes(), "6\0".as_bytes(), "-\0".as_bytes()],
        ["1\0".as_bytes(), "2\0".as_bytes(), "3\0".as_bytes(), "+\0".as_bytes()],
        ["0\0".as_bytes(), "00\0".as_bytes(), "=\0".as_bytes(), "=\0".as_bytes()],
    ];
    let bw = 96; let bh = 62; let gap = 14;
    let grid_w = 4 * bw + 3 * gap;
    let x0 = (w - grid_w) / 2;
    let y0 = 176;
    let mut r = 0i32;
    while r < 5 {
        let mut c = 0i32;
        while c < 4 {
            let x = x0 + c * (bw + gap);
            let y = y0 + r * (bh + gap);
            let lbl = LABELS[r as usize][c as usize];
            let is_op = c == 3 || (r == 4 && (c == 2 || c == 3));
            let is_top = r == 0;
            let (ct, cb, col) = if is_op { (0xFFB13B, 0xF08A00, WHITE) }
                else if is_top { (0xB4B8C2, 0x8F949F, 0x15171D) }
                else { (0x30343F, 0x242832, WHITE) };
            rrect_grad(x, y, bw, bh, 20, ct, cb);
            let ll = zlen_buf(lbl);
            let ls = core::slice::from_raw_parts(lbl.as_ptr(), ll);
            let sc = if ll == 1 { 2 } else { 1 };
            let tw = txt_w(ls, sc);
            let th = if sc == 2 { 32 } else { 16 };
            txt(x + (bw - tw) / 2, y + (bh - th) / 2, ls, sc, col);
            c += 1;
        }
        r += 1;
    }
    let hint_w = txt_w(T_CALC_NOTE, 1);
    txt((w - hint_w) / 2, h - 58, T_CALC_NOTE, 1, 0x7F879B);
    draw_home_indicator(g, true);
}

unsafe fn calc_click(g: &Geo, d: &mut Desk, x: i32, y: i32) {
    let w = g.w;
    let bw = 96; let bh = 62; let gap = 14;
    let grid_w = 4 * bw + 3 * gap;
    let x0 = (w - grid_w) / 2;
    let y0 = 176;
    if x < x0 || y < y0 { return; }
    let c = (x - x0) / (bw + gap);
    let r = (y - y0) / (bh + gap);
    if c >= 0 && c < 4 && r >= 0 && r < 5 {
        /* 落在间隙里不算 */
        let bx = x0 + c * (bw + gap);
        let by = y0 + r * (bh + gap);
        if x - bx >= bw || y - by >= bh { return; }
        let key: u8 = match (r, c) {
            (0, 0) => b'C', (0, 1) => b'c', (0, 2) => b'%', (0, 3) => b'/',
            (1, 0) => b'7', (1, 1) => b'8', (1, 2) => b'9', (1, 3) => b'*',
            (2, 0) => b'4', (2, 1) => b'5', (2, 2) => b'6', (2, 3) => b'-',
            (3, 0) => b'1', (3, 1) => b'2', (3, 2) => b'3', (3, 3) => b'+',
            (4, 0) => b'0', (4, 1) => b'o', (4, 2) => b'=', (4, 3) => b'=',
            _ => 0,
        };
        if key == b'o' {
            calc_digit(d, 0); calc_digit(d, 0);
        } else if key == b'%' {
            /* 整数计算器：% 当清零 C 处理 */
            calc_clear(d);
        } else if key == b'c' {
            /* +/- 取反 */
            d.calc_cur = -d.calc_cur;
        } else if key != 0 {
            calc_press(d, key);
        }
    }
}

unsafe fn paint_app(g: &Geo, d: &mut Desk, app: i32) {
    let ck = read_clock();
    match app {
        x if x == APP_FILES => paint_files(g, d, &ck),
        x if x == APP_NOTES => paint_notes(g, d, &ck),
        x if x == APP_CALC => paint_calc(g, d, &ck),
        _ => {},
    }
}

/* ═══════════════════════════════════════════════════════════
 *  台前调度（iPadOS 风格）：一个前台运行，后台挂起，卡片横向浏览
 * ═══════════════════════════════════════════════════════════ */
fn ease_out(p: i32) -> i32 {
    if p <= 0 { return 0; }
    if p >= 1000 { return 1000; }
    let q = 1000 - p;
    1000 - (q * q / 1000 * q) / 1000
}

unsafe fn sw_rebuild(d: &mut Desk) {
    /* 运行中的按最近使用排前面，其余按默认顺序补后面 */
    let mut n = 0usize;
    let mut i = 0usize;
    while i < NAPPS {
        if d.running[i] && n < NAPPS {
            d.sw_order[n] = i as i32;
            n += 1;
        }
        i += 1;
    }
    /* 运行中的按 used_tick 降序（简单冒泡） */
    let mut a = 1usize;
    while a < n {
        let key = d.sw_order[a];
        let kt = d.used_tick[key as usize];
        let mut b = a;
        while b > 0 && d.used_tick[d.sw_order[b - 1] as usize] < kt {
            d.sw_order[b] = d.sw_order[b - 1];
            b -= 1;
        }
        d.sw_order[b] = key;
        a += 1;
    }
    let mut j = 0i32;
    while j < NAPPS as i32 && n < NAPPS {
        let mut exists = false;
        let mut k = 0usize;
        while k < n { if d.sw_order[k] == j { exists = true; break; } k += 1; }
        if !exists { d.sw_order[n] = j; n += 1; }
        j += 1;
    }
    while n < NAPPS { d.sw_order[n] = 0; n += 1; }
}

fn sw_index_of(d: &Desk, app: i32) -> i32 {
    let mut i = 0i32;
    while i < NAPPS as i32 {
        if d.sw_order[i as usize] == app { return i; }
        i += 1;
    }
    0
}

#[derive(Clone, Copy)]
struct CardRect { x: i32, y: i32, w: i32, h: i32 }

fn sw_card_rect(g: &Geo, d: &Desk, idx: i32) -> CardRect {
    let dx = idx - d.sw_sel;
    let ad = if dx < 0 { -dx } else { dx };
    let cw = if ad == 0 { 286 } else if ad == 1 { 238 } else { 218 };
    let ch = if ad == 0 { 388 } else if ad == 1 { 326 } else { 296 };
    let mut cx = g.w / 2 + dx * 272;
    /* 选中卡片拖动时跟随手指上移 */
    let mut dy = 0;
    if idx == d.sw_sel && d.sw_drag == idx { dy = -d.sw_dy; }
    CardRect { x: cx - cw / 2, y: (g.h - ch) / 2 - 14 + dy, w: cw, h: ch }
}

unsafe fn sw_card_at(g: &Geo, d: &Desk, x: i32, y: i32) -> i32 {
    /* 先测中间的选中卡片，再向两侧 */
    let mut off = 0i32;
    while off < NAPPS as i32 {
        let cands: [i32; 2] = [d.sw_sel - off, d.sw_sel + off];
        let mut k = 0usize;
        while k < 2 {
            let idx = cands[k];
            if idx >= 0 && idx < NAPPS as i32 && (off > 0 || k == 0) {
                let r = sw_card_rect(g, d, idx);
                if x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h { return idx; }
            }
            k += 1;
        }
        off += 1;
    }
    -1
}

unsafe fn paint_stage_bg(g: &Geo) {
    const STOPS: [(i32, u32); 4] = [(0, 0x121735), (420, 0x232B5C), (760, 0x161C40), (1000, 0x0A0E22)];
    let mut y = 0i32;
    while y < g.h {
        let c = grad_stops(&STOPS, y * 1000 / g.h);
        fill(0, y, g.w, 1, c);
        y += 1;
    }
    /* 两团柔光：左蓝右紫 */
    circle_blend(g, g.w / 5, g.h / 4, 150, 0x4C7DFF, 40, 0, 0, g.w, g.h);
    circle_blend(g, g.w - 140, g.h / 3, 170, 0x8A5CFF, 34, 0, 0, g.w, g.h);
}

unsafe fn draw_mini_rows(x: i32, y: i32, w: i32, n: i32, col: u32, gap: i32) {
    let mut i = 0i32;
    while i < n {
        blend_rrect(x, y + i * gap, w, 5, 2, col, 145);
        i += 1;
    }
}

/* 卡片里的应用缩略预览 */
unsafe fn draw_preview(g: &Geo, app: i32, r: &CardRect, active: bool) {
    let _ = g;
    let (x, y, w, h) = (r.x, r.y, r.w, r.h);
    blend_rrect(x - 8, y + 12, w + 16, h + 10, 30, 0x02040C, 90);
    let appd = &APPS[app as usize];
    if app == APP_FILES {
        rrect_grad(x, y, w, h, 26, 0xF2F6FF, 0xDCE7FA);
        fill(x + 1, y + 30, w - 2, 1, 0xE1E8F5);
        fill(x + 1, y + 31, w * 26 / 100, h - 32, 0xE3ECFA);
        fill(x + w * 26 / 100, y + 31, 1, h - 32, 0xD5DFEF);
        draw_mini_rows(x + 12, y + 46, w * 16 / 100, 5, 0x6C7FA0, 22);
        let bx = x + w * 31 / 100;
        let bw = w * 60 / 100;
        let mut i = 0i32;
        while i < 5 {
            let yy = y + 48 + i * 42;
            if i == 0 { blend_rrect(bx - 4, yy - 6, bw + 8, 30, 7, 0x2F7BFF, 34); }
            rrect_grad(bx, yy, 20, 20, 6, 0x72D8FF, 0x2878EC);
            blend_rrect(bx + 28, yy + 6, bw - 84, 6, 3, 0x4D5B75, 150);
            i += 1;
        }
    } else if app == APP_NOTES {
        rrect_grad(x, y, w, h, 26, 0xFFFCF0, 0xFFF3D2);
        fill(x + 1, y + 30, w - 2, 1, 0xEEDFB8);
        blend_rrect(x + 20, y + 48, w * 42 / 100, 12, 5, 0x3B342A, 180);
        draw_mini_rows(x + 20, y + 84, w - 44, 7, 0x5C5344, 26);
        blend_rrect(x + 20, y + 84 + 7 * 26 + 6, 3, 20, 1, 0xE8900A, 255);
    } else if app == APP_CALC {
        rrect_grad(x, y, w, h, 26, 0x1C2029, 0x0B0D12);
        blend_rrect(x + w / 3, y + 56, w / 3, 22, 6, WHITE, 200);
        let bw = w * 16 / 100; let bh = h * 10 / 100; let gp = w * 4 / 100;
        let gx = x + (w - (bw * 4 + gp * 3)) / 2;
        let gy = y + 104;
        let mut rr = 0i32;
        while rr < 5 {
            let mut cc = 0i32;
            while cc < 4 {
                let c = if cc == 3 || (rr == 4 && cc >= 2) { 0xF29A0C }
                    else if rr == 0 { 0x747A88 } else { 0x2B303B };
                rrect_grad(gx + cc * (bw + gp), gy + rr * (bh + gp), bw, bh, 9, c, c);
                cc += 1;
            }
            rr += 1;
        }
    } else if app == APP_STORE || app == APP_SET {
        rrect_grad(x, y, w, h, 26, appd.top, appd.bot);
        blend_rrect(x + w / 5, y + 20, w * 3 / 5, 22, 11, WHITE, 40);
        let gw = txt_w(appd.glyph, 4);
        txt(x + (w - gw) / 2 + 2, y + h / 2 - 46, appd.glyph, 4, mix(appd.bot, 0x000000, 60, 100));
        txt(x + (w - gw) / 2, y + h / 2 - 48, appd.glyph, 4, WHITE);
        let nmw = txt_w(appd.name, 2);
        txt(x + (w - nmw) / 2, y + h - 72, appd.name, 2, WHITE);
        let sub = if app == APP_STORE { "在线安装 · ELF\0".as_bytes() } else { "显示 · 外观 · 输入 · 账户\0".as_bytes() };
        let sw = txt_w(sub, 1);
        txt(x + (w - sw) / 2, y + h - 38, sub, 1, 0xEAF1FF);
    } else {
        rrect_grad(x, y, w, h, 26, 0x1A2029, 0x0A0D12);
        blend_rrect(x + w / 5, y + 20, w * 3 / 5, 22, 11, WHITE, 24);
        txt(x + 22, y + 48, b"> wjzos>\0", 1, 0x7EE787);
        draw_mini_rows(x + 22, y + 76, w - 60, 2, 0x9FB3D1, 16);
        txt(x + 22, y + 112, b">_ foreground\0", 1, 0x7EE787);
        draw_mini_rows(x + 22, y + 140, w * 54 / 100, 3, 0x5D6B82, 16);
        let nmw = txt_w(appd.name, 2);
        txt(x + (w - nmw) / 2, y + h - 52, appd.name, 2, WHITE);
    }
    /* 圆角遮罩边 + 高光 */
    blend_rrect(x, y, w, 30, 20, WHITE, if active { 26 } else { 14 });
    if active {
        blend_rrect(x - 2, y - 2, w + 4, h + 4, 28, WHITE, 90);
    }
    /* 状态徽标 */
    let running = unsafe { d_running_flag(app) };
    let is_fg = unsafe { d_fg_val() == app };
    let (badge, bc) = if is_fg { ("前台运行\0".as_bytes(), 0x1E9E5A) }
        else if running { ("已挂起\0".as_bytes(), 0xB8790A) }
        else { ("未启动\0".as_bytes(), 0x5B6478) };
    let bw2 = txt_w(badge, 1) + 16;
    rrect_grad(x + 12, y + 12, bw2, 22, 11, bc, bc);
    txt(x + 20, y + 15, badge, 1, WHITE);
}

/* 卡片预览里读取全局状态的小钩子（由 paint_switcher 设置） */
static mut SW_VIEW_RUNNING: [bool; NAPPS] = [false; NAPPS];
static mut SW_VIEW_FG: i32 = -1;
unsafe fn d_running_flag(app: i32) -> bool {
    if app >= 0 && (app as usize) < NAPPS { SW_VIEW_RUNNING[app as usize] } else { false }
}
unsafe fn d_fg_val() -> i32 { SW_VIEW_FG }

unsafe fn paint_switcher(g: &Geo, d: &Desk) {
    paint_stage_bg(g);
    wjz_ui_bg_save();          /* 干净的调度背景存档，之后只恢复背景+重画卡片 */
    paint_switcher_overlay(g, d);
}

unsafe fn paint_switcher_overlay(g: &Geo, d: &Desk) {
    SW_VIEW_FG = d.fg;
    let mut k = 0usize;
    while k < NAPPS { SW_VIEW_RUNNING[k] = d.running[k]; k += 1; }
    /* 顶部标题 */
    let tw = txt_w(T_STAGE, 3);
    txt_b(g.w / 2 - tw / 2, 30, T_STAGE, 3, WHITE);
    let sw = txt_w(T_STAGE_SUB, 1);
    txt(g.w / 2 - sw / 2, 86, T_STAGE_SUB, 1, 0xAEB9D8);

    /* 卡片：从远到近绘制，选中卡片最后压在最上面 */
    let mut dist = 3i32;
    while dist >= 1 {
        let lo = d.sw_sel - dist;
        let hi = d.sw_sel + dist;
        let mut k2 = 0usize;
        while k2 < NAPPS {
            let idx = k2 as i32;
            if idx == lo || idx == hi {
                if idx >= 0 && idx < NAPPS as i32 {
                    let app = d.sw_order[idx as usize];
                    let r = sw_card_rect(g, d, idx);
                    /* 越远越暗 */
                    let dima = if dist == 1 { 55 } else { 95 };
                    draw_preview(g, app, &r, false);
                    blend_rrect(r.x, r.y, r.w, r.h, 26, 0x0B1024, dima);
                }
            }
            k2 += 1;
        }
        dist -= 1;
    }
    /* 选中卡片 */
    let sal = d.sw_sel;
    if sal >= 0 && sal < NAPPS as i32 {
        let app = d.sw_order[sal as usize];
        let r = sw_card_rect(g, d, sal);
        draw_preview(g, app, &r, true);
        /* 卡片下方图标 + 名称 */
        let mut cx = r.x + r.w / 2;
        let mut cy = r.y + r.h + 42;
        if cy > g.h - 54 { cy = g.h - 54; }
        if cy < r.y + r.h + 20 { cx = r.x + r.w / 2; }
        draw_tile(cx, cy + 22, 44, app as usize);
        let nm = APPS[app as usize].name;
        let nw = txt_w(nm, 2);
        txt_b(cx - nw / 2, cy + 26, nm, 2, WHITE);
        if d.sw_dy > 90 {
            let tip = "松开关闭应用\0".as_bytes();
            let tw2 = txt_w(tip, 1);
            let gy = r.y - 40;
            rrect_grad(g.w / 2 - tw2 / 2 - 16, gy, tw2 + 32, 28, 14, 0xFF5A5A, 0xD83838);
            txt(g.w / 2 - tw2 / 2, gy + 6, tip, 1, WHITE);
        }
    }
    /* 底部提示 + Home 指示条 */
    let hw = txt_w(T_STAGE_HINT, 1);
    txt(g.w / 2 - hw / 2, g.h - 34, T_STAGE_HINT, 1, 0xA9B4D2);
    draw_home_indicator(g, true);
    /* 页点 */
    let mut i = 0i32;
    while i < NAPPS as i32 {
        let on = i == d.sw_sel;
        let c = if on { WHITE } else { 0x66708E };
        disc(g.w / 2 + (i - 2) * 16 - 2, g.h - 50, if on { 3 } else { 2 }, c);
        i += 1;
    }
}

unsafe fn open_switcher(g: &Geo, d: &mut Desk) {
    if d.sw_open { return; }
    if d.ctx_open { close_ctx(g, d); }
    if d.menu_open >= 0 { close_menu(g, d); }
    d.win = WIN_NONE;
    d.sw_prev = d.fg;
    sw_rebuild(d);
    d.sw_sel = if d.fg >= 0 { sw_index_of(d, d.fg) } else { 0 };
    d.sw_open = true;
    d.sw_drag = -1;
    d.sw_dy = 0;
    d.sw_t0 = wjz_ui_now_ms();
    cur_hide();
    paint_switcher(g, d);
    cur_show();
}

unsafe fn sw_repaint(g: &Geo, d: &Desk) {
    cur_hide();
    wjz_ui_bg_restore();
    paint_switcher_overlay(g, d);
    cur_show();
}

unsafe fn sw_close_to(g: &Geo, d: &mut Desk, to_home: bool) {
    d.sw_open = false;
    d.sw_drag = -1;
    d.sw_dy = 0;
    d.hover_dock = -1;
    d.hover_desk = -1;
    let prev = d.sw_prev;
    cur_hide();
    if !to_home && prev >= 0 && prev < 3 && d.running[prev as usize] {
        d.fg = prev;
        paint_app(g, d, prev);
        cur_show();
    } else {
        d.fg = APP_NONE;
        if wjz_ui_home_restore() != 0 {
            paint_all(g, d);
        }
        let ck = read_clock();
        paint_menubar(g, d, &ck);
        wjz_ui_home_save();
        cur_show();
    }
}

unsafe fn sw_close_card(g: &Geo, d: &mut Desk, idx: i32) {
    if idx < 0 || idx >= NAPPS as i32 { return; }
    let app = d.sw_order[idx as usize];
    if app >= 0 && (app as usize) < NAPPS {
        d.running[app as usize] = false;
        d.used_tick[app as usize] = 0;
        if d.fg == app { d.fg = APP_NONE; }
        if d.sw_prev == app { d.sw_prev = APP_NONE; }
    }
    sw_rebuild(d);
    if d.sw_sel >= NAPPS as i32 { d.sw_sel = NAPPS as i32 - 1; }
    if d.sw_sel < 0 { d.sw_sel = 0; }
    sw_repaint(g, d);
}

/* ═══════════════════════════════════════════════════════════
 *  启动 / 回到桌面 缩放动画
 * ═══════════════════════════════════════════════════════════ */
fn dock_tile_rect(g: &Geo, app: i32) -> (i32, i32, i32, i32) {
    let cx = g.dock_x + DOCK_PAD + SLOT / 2 + app * SLOT;
    let bottom = g.dock_y + g.dock_h - 9;
    (cx - TILE / 2, bottom - TILE, TILE, TILE)
}

/* 只恢复上一帧卡片的脏矩形，再画新卡片；背景快照由 C 层直接内存拷贝 */
unsafe fn render_anim_frame(g: &Geo, d: &mut Desk, e: i32) {
    if d.anim_pw > 0 {
        wjz_ui_bg_restore_rect(d.anim_px, d.anim_py, d.anim_pw, d.anim_ph);
        d.anim_pw = 0;
    }
    /* 用 ease-out 插值出发矩形 → 目标矩形 */
    let x = d.ax0 + (d.ax1 - d.ax0) * e / 1000;
    let y = d.ay0 + (d.ay1 - d.ay0) * e / 1000;
    let w = d.aw0 + (d.aw1 - d.aw0) * e / 1000;
    let h = d.ah0 + (d.ah1 - d.ah0) * e / 1000;
    let rad = 26 * (1000 - e) / 1000 + 2;
    let app = d.anim_app;
    let a = &APPS[app as usize];
    blend_rrect(x - 10, y + 12, w + 20, h + 14, rad + 8, 0x02040C, 70);
    rrect_grad(x, y, w, h, rad, a.top, a.bot);
    blend_rrect(x + w / 8, y + 2, w * 3 / 4, imax(8, h / 8), rad / 2, WHITE, 34);
    /* 图标字形随尺寸缩放 */
    let minwh = imin(w, h);
    let gs = if minwh > 260 { 4 } else if minwh > 130 { 3 } else if minwh > 64 { 2 } else { 1 };
    let gw = txt_w(a.glyph, gs);
    let gh = 16 * gs;
    let gx = x + (w - gw) / 2;
    let gy = y + (h - gh) / 2;
    let sh = mix(a.bot, 0x000000, 55, 100);
    txt(gx + 1, gy + 2, a.glyph, gs, sh);
    txt(gx, gy, a.glyph, gs, WHITE);
    /* 大卡片上补应用名，让小窗也像一张应用预览 */
    if w >= 220 {
        let nm = a.name;
        let nw = txt_w(nm, 2);
        txt(x + (w - nw) / 2 + 1, y + h - 62, nm, 2, mix(a.bot, 0x000000, 55, 100));
        txt(x + (w - nw) / 2, y + h - 64, nm, 2, WHITE);
    }
    /* 记录本帧卡片(含阴影)覆盖范围，供下一帧恢复背景 */
    let mut x0 = x - 16; let mut y0 = y - 4;
    let mut x1 = x + w + 16; let mut y1 = y + h + 30;
    if x0 < 0 { x0 = 0; } if y0 < 0 { y0 = 0; }
    if x1 > g.w { x1 = g.w; } if y1 > g.h { y1 = g.h; }
    d.anim_px = x0; d.anim_py = y0;
    d.anim_pw = x1 - x0; d.anim_ph = y1 - y0;
}

/* 居中的启动小窗（限制像素预算：真实硬件足够大，QEMU TCG 也能几帧画完） */
fn splash_rect(g: &Geo) -> (i32, i32, i32, i32) {
    let sw = if g.w >= 900 { 380 } else { g.w * 45 / 100 };
    let sh = if g.h >= 600 { 400 } else { g.h * 55 / 100 };
    ((g.w - sw) / 2, (g.h - sh) / 2 - 18, sw, sh)
}

unsafe fn start_launch_anim(g: &Geo, d: &mut Desk, app: i32,
                             sx: i32, sy: i32, sw: i32, sh: i32, from_sw: bool) {
    d.sw_open = false;
    d.win = WIN_NONE;
    d.ctx_open = false;
    d.menu_open = -1;
    d.running[app as usize] = true;
    d.use_seq = d.use_seq.wrapping_add(1);
    d.used_tick[app as usize] = d.use_seq;
    d.anim = 1;
    d.anim_app = app;
    d.anim_t0 = wjz_ui_now_ms();
    d.anim_last = d.anim_t0;
    d.anim_frame = 0;
    d.anim_frames = 5;
    let (tx, ty, tw, th) = splash_rect(g);
    d.ax0 = sx; d.ay0 = sy; d.aw0 = sw; d.ah0 = sh;
    d.ax1 = tx; d.ay1 = ty; d.aw1 = tw; d.ah1 = th;
    d.anim_from_sw = from_sw;
    d.anim_exit = app == APP_TERM;
    d.anim_px = 0; d.anim_py = 0; d.anim_pw = 0; d.anim_ph = 0;
    cur_hide();
    if from_sw {
        /* 直接以当前调度器画面为底，卡片从原位置放大到中央 */
        wjz_ui_bg_save();
    } else {
        /* 不覆盖干净桌面缓存（避免把 hover 提示框/高亮存进去），只压暗当前画面 */
        wjz_ui_dim(0, 0, g.w, g.h, 2, 5);
        wjz_ui_bg_save();
    }
    render_anim_frame(g, d, ease_out(0));
    cur_show();
}

unsafe fn start_home_anim(g: &Geo, d: &mut Desk) {
    if d.fg < 0 || d.fg >= 3 { d.fg = APP_NONE; cur_hide(); paint_all(g, d); cur_show(); return; }
    let app = d.fg;
    let (tx, ty, tw, th) = dock_tile_rect(g, app);
    let (sx, sy, sw, sh) = splash_rect(g);
    d.anim = 2;
    d.anim_app = app;
    d.anim_t0 = wjz_ui_now_ms();
    d.anim_last = d.anim_t0;
    d.anim_frame = 0;
    d.anim_frames = 5;
    d.ax0 = sx; d.ay0 = sy; d.aw0 = sw; d.ah0 = sh;
    d.ax1 = tx; d.ay1 = ty; d.aw1 = tw; d.ah1 = th;
    d.anim_from_sw = false;
    d.anim_exit = false;
    d.anim_px = 0; d.anim_py = 0; d.anim_pw = 0; d.anim_ph = 0;
    cur_hide();
    /* 先用缓存的桌面底图恢复，再只画缩小的应用卡片，不重画壁纸 */
    if wjz_ui_home_restore() != 0 {
        paint_all(g, d);
        wjz_ui_home_save();
    }
    wjz_ui_bg_save();
    render_anim_frame(g, d, ease_out(0));
    cur_show();
}

/* 启动完成后真正进入应用 */
unsafe fn finish_launch(g: &Geo, d: &mut Desk, quit: &mut bool) {
    let app = d.anim_app;
    d.anim = 0;
    if app == APP_TERM {
        *quit = true;
        return;
    }
    if app >= APP_STORE {
        /* 系统应用仍走原来的全屏循环（商店 / 设置） */
        d.fg = APP_NONE;
        cur_hide();
        wjz_desk_launch(if app == APP_STORE { 0 } else { 1 });
        /* 回来后恢复缓存的桌面，应用保留在台前调度里 */
        if wjz_ui_home_restore() != 0 {
            paint_all(g, d);
            wjz_ui_home_save();
        }
        let ck = read_clock();
        paint_menubar(g, d, &ck);
        wjz_ui_home_save();
        wjz_ui_cursor(2, d.last_mx, d.last_my);
        return;
    }
    d.fg = app;
    if app == APP_FILES && !FILES_INIT {
        FILES_PATH[0] = b'/'; FILES_PATH[1] = 0;
        FILES_INIT = true;
        files_load(d);
    }
    if app == APP_NOTES { note_init(d); }
    if app == APP_CALC && d.calc_op == 0 && d.calc_cur == 0 { d.calc_fresh = true; }
    cur_hide();
    paint_app(g, d, app);
    cur_show();
}

/* 按帧数推进（不依赖虚拟机里偏慢的单调时钟） */
unsafe fn update_anim(g: &Geo, d: &mut Desk, quit: &mut bool) {
    if d.anim == 0 { return; }
    let now = wjz_ui_now_ms();
    if now - d.anim_last < 36 { return; }
    d.anim_last = now;
    d.anim_frame += 1;
    if d.anim_frame >= d.anim_frames {
        let kind = d.anim;
        if kind == 1 {
            finish_launch(g, d, quit);
        } else {
            if d.anim_pw > 0 {
                wjz_ui_bg_restore_rect(d.anim_px, d.anim_py, d.anim_pw, d.anim_ph);
                d.anim_pw = 0;
            }
            d.anim = 0;
            d.fg = APP_NONE;
        }
        return;
    }
    let p = d.anim_frame * 1000 / d.anim_frames;
    cur_hide();
    render_anim_frame(g, d, ease_out(p));
    cur_show();
}

/* ═══════════════════════════════════════════════════════════
 *  整屏绘制 / 动作 / 事件
 * ═══════════════════════════════════════════════════════════ */
unsafe fn paint_all(g: &Geo, d: &Desk) {
    paint_wall_rect(g, 0, 0, g.w, g.h);
    let mut i = 0usize;
    while i < NDI {
        draw_desktop_icon(g, d, i);
        i += 1;
    }
    draw_dock_body(g, d);
    let ck = read_clock();
    paint_menubar(g, d, &ck);
    if d.menu_open >= 0 {
        draw_drop(g, d);
    }
    if d.win == WIN_ABOUT {
        draw_about(g, &ck);
    } else if d.win == WIN_KEYS {
        draw_keys(g);
    }
    if d.ctx_open {
        draw_ctx_menu(g, d);
    }
}

unsafe fn set_sel(g: &Geo, d: &mut Desk, i: usize) {
    if i == d.sel { return; }
    d.sel = i;
    repaint_dock(g, d);
}

/* 启动应用：带 iPadOS 风格从 Dock 图标放大的启动动画。
 * 0..5 = APPS（文件/备忘录/计算器/商店/设置/终端），6 = 台前调度 */
unsafe fn launch_app(g: &Geo, d: &mut Desk, app: i32, from_mouse: bool, quit: &mut bool) {
    let _ = from_mouse;
    let _ = quit;
    if app == DOCK_SLOTS - 1 {
        open_switcher(g, d);
        return;
    }
    if app < 0 || app >= NAPPS as i32 { return; }
    let (sx, sy, sw, sh) = dock_tile_rect(g, app);
    start_launch_anim(g, d, app, sx, sy, sw, sh, false);
}

unsafe fn run_action(g: &Geo, d: &mut Desk, act: i32, from_mouse: bool, quit: &mut bool) {
    match act {
        A_ABOUT => open_window(g, d, WIN_ABOUT),
        A_KEYS => open_window(g, d, WIN_KEYS),
        A_STORE => launch_app(g, d, APP_STORE, from_mouse, quit),
        A_SETTINGS => launch_app(g, d, APP_SET, from_mouse, quit),
        A_FILES => launch_app(g, d, APP_FILES, from_mouse, quit),
        A_NOTES => launch_app(g, d, APP_NOTES, from_mouse, quit),
        A_CALC => launch_app(g, d, APP_CALC, from_mouse, quit),
        A_STAGE => open_switcher(g, d),
        A_TERMINAL => launch_app(g, d, APP_TERM, from_mouse, quit),
        A_REBOOT => { wjz_desk_power(1); }
        A_POWEROFF => { wjz_desk_power(2); }
        A_REPAINT => {
            cur_hide();
            paint_all(g, d);
            cur_show();
        }
        A_DEFAULT => {
            if d.sel != 0 {
                cur_hide();
                set_sel(g, d, 0);
                cur_show();
            }
        }
        _ => {}
    }
}

unsafe fn menu_key(g: &Geo, d: &mut Desk, ch: i32, quit: &mut bool) {
    let m = d.menu_open;
    if m < 0 { return; }
    if ch == 27 {
        cur_hide();
        close_menu(g, d);
        cur_show();
        return;
    }
    if ch == 0x84 || ch == 0x83 {
        let nj = if ch == 0x84 { (m + 1) % 4 } else { (m + 3) % 4 };
        cur_hide();
        switch_menu(g, d, nj);
        cur_show();
        return;
    }
    if ch == 0x82 || ch == 0x81 || ch == 9 {
        let dir = if ch == 0x81 { -1 } else { 1 };
        let ni = next_item(m, d.hover_item, dir);
        if ni >= 0 && ni != d.hover_item {
            d.hover_item = ni;
            cur_hide();
            redraw_drop(g, d);
            cur_show();
        }
        return;
    }
    if ch == '\r' as i32 || ch == '\n' as i32 || ch == 32 {
        if d.hover_item < 0 {
            let ni = next_item(m, -1, 1);
            if ni >= 0 {
                d.hover_item = ni;
                cur_hide();
                redraw_drop(g, d);
                cur_show();
            }
        } else {
            let idx = d.hover_item;
            let act = menu_act(m, idx);
            if act != A_NONE {
                cur_hide();
                close_menu(g, d);
                cur_show();
                run_action(g, d, act, false, quit);
            }
        }
    }
}

unsafe fn handle_key(g: &Geo, d: &mut Desk, ch: i32, quit: &mut bool) {
    if d.ctx_open {
        if ch == 27 {
            cur_hide();
            close_ctx(g, d);
            cur_show();
        } else if ch == 0x82 || ch == 0x81 || ch == 9 {
            let dir = if ch == 0x81 { -1 } else { 1 };
            let ni = ctx_next(d.ctx_hover, dir);
            if ni >= 0 && ni != d.ctx_hover {
                d.ctx_hover = ni;
                cur_hide();
                redraw_ctx(g, d);
                cur_show();
            }
        } else if ch == '\r' as i32 || ch == '\n' as i32 || ch == 32 {
            let idx = if d.ctx_hover >= 0 { d.ctx_hover } else { ctx_next(-1, 1) };
            if idx >= 0 {
                let act = ctx_act(idx);
                if act != A_NONE {
                    cur_hide();
                    close_ctx(g, d);
                    cur_show();
                    run_action(g, d, act, false, quit);
                }
            }
        }
        return;
    }
    if d.win != WIN_NONE {
        if ch == 27 || ch == '\r' as i32 || ch == '\n' as i32 || ch == 32 {
            cur_hide();
            close_window(g, d);
            cur_show();
        }
        return;
    }
    if d.menu_open >= 0 {
        menu_key(g, d, ch, quit);
        return;
    }
    if ch == 9 {                     /* Tab: 台前调度 */
        open_switcher(g, d);
        return;
    }
    let napps = NAPPS as i32;
    if ch == 0x81 || ch == 0x83 {
        cur_hide();
        set_sel(g, d, ((d.sel as i32 + napps - 1) % napps) as usize);
        cur_show();
    } else if ch == 0x82 || ch == 0x84 {
        cur_hide();
        set_sel(g, d, ((d.sel as i32 + 1) % napps) as usize);
        cur_show();
    } else if ch == '\r' as i32 || ch == '\n' as i32 || ch == 32 {
        launch_app(g, d, d.sel as i32, false, quit);
    } else if ch >= '1' as i32 && ch <= '6' as i32 {
        let i = (ch - '1' as i32) as usize;
        cur_hide();
        set_sel(g, d, i);
        cur_show();
    } else if ch == '7' as i32 {
        cur_hide();
        set_sel(g, d, 6);
        cur_show();
    }
}

unsafe fn handle_mouse(g: &Geo, d: &mut Desk, x: i32, y: i32,
                       buttons: i32, prev_buttons: i32, wheel: i32, quit: &mut bool) {
    d.last_mx = x;
    d.last_my = y;
    let left = (buttons & 1) != 0;
    let pressed = left && (prev_buttons & 1) == 0;
    let rpressed = (buttons & 2) != 0 && (prev_buttons & 2) == 0;
    let mpressed = (buttons & 4) != 0 && (prev_buttons & 4) == 0;
    wjz_ui_dbg(0x30 | (buttons & 7));

    /* 1) 窗口在最前 */
    if d.win != WIN_NONE {
        let (wx, wy, ww, wh) = win_rect(g, d.win);
        let inside = x >= wx && x < wx + ww && y >= wy && y < wy + wh;
        if pressed {
            let in_close = x >= wx + 10 && x <= wx + 76 && y >= wy + 6 && y <= wy + 30;
            if in_close || !inside {
                cur_hide();
                close_window(g, d);
                cur_show();
            }
        } else if mpressed && inside {
            /* 中键点窗口内部: 关闭窗口 */
            cur_hide();
            close_window(g, d);
            cur_show();
        }
        return;
    }

    /* 2) 右键菜单展开 */
    if d.ctx_open {
        let dr = ctx_geom(g, d);
        let inside = x >= dr.x && x < dr.x + dr.w && y >= dr.y && y < dr.y + dr.h;
        let idx = if inside { ctx_item_at(g, d, x, y) } else { -1 };
        if pressed {
            if idx >= 0 {
                let act = ctx_act(idx);
                cur_hide();
                close_ctx(g, d);
                cur_show();
                if act != A_NONE {
                    run_action(g, d, act, true, quit);
                }
            } else {
                cur_hide();
                close_ctx(g, d);
                cur_show();
            }
            return;
        }
        if rpressed || mpressed {
            cur_hide();
            close_ctx(g, d);
            cur_show();
            return;
        }
        if wheel != 0 {
            let dir = if wheel > 0 { -1 } else { 1 };
            let ni = ctx_next(d.ctx_hover, dir);
            if ni >= 0 && ni != d.ctx_hover {
                d.ctx_hover = ni;
                cur_hide();
                redraw_ctx(g, d);
                cur_show();
            }
            return;
        }
        if buttons == 0 && idx != d.ctx_hover {
            d.ctx_hover = idx;
            cur_hide();
            redraw_ctx(g, d);
            cur_show();
        }
        return;
    }

    /* 3) 顶部下拉菜单展开 */
    if d.menu_open >= 0 {
        let m = d.menu_open;
        if rpressed {
            cur_hide();
            close_menu(g, d);
            cur_show();
            return;
        }
        if y < g.mb {
            let hj = title_hit(g, x);
            if pressed {
                cur_hide();
                if hj == m {
                    close_menu(g, d);
                } else if hj >= 0 {
                    switch_menu(g, d, hj);
                } else {
                    close_menu(g, d);
                }
                cur_show();
            } else if hj >= 0 && hj != m {
                cur_hide();
                switch_menu(g, d, hj);
                cur_show();
            }
            return;
        }
        if wheel != 0 {
            let dir = if wheel > 0 { -1 } else { 1 };
            let ni = next_item(m, d.hover_item, dir);
            if ni >= 0 && ni != d.hover_item {
                d.hover_item = ni;
                cur_hide();
                redraw_drop(g, d);
                cur_show();
            }
            return;
        }
        let dr = drop_geom(g, m);
        if x >= dr.x && x < dr.x + dr.w && y >= dr.y && y < dr.y + dr.h {
            let idx = menu_item_at(g, m, x, y);
            if pressed {
                if idx >= 0 {
                    let act = menu_act(m, idx);
                    cur_hide();
                    close_menu(g, d);
                    cur_show();
                    run_action(g, d, act, true, quit);
                }
            } else if buttons == 0 && idx != d.hover_item {
                d.hover_item = idx;
                cur_hide();
                redraw_drop(g, d);
                cur_show();
            }
            return;
        }
        if pressed {
            cur_hide();
            close_menu(g, d);
            cur_show();
        } else if buttons == 0 && d.hover_item >= 0 {
            d.hover_item = -1;
            cur_hide();
            redraw_drop(g, d);
            cur_show();
        }
        return;
    }

    /* 4) 桌面普通状态 */
    let hbar = if y < g.mb { title_hit(g, x) } else { -1 };
    let hdesk = if hbar < 0 { di_hit(g, x, y) } else { -1 };
    let hdock = if hbar < 0 && hdesk < 0 { dock_hit(g, x, y) } else { -1 };

    /* 右键: 弹出桌面上下文菜单 */
    if rpressed {
        if y >= g.mb {
            cur_hide();
            open_ctx(g, d, x, y);
            cur_show();
        }
        return;
    }

    /* 中键: 点图标/Dock 启动应用; 空白处切换选中应用 */
    if mpressed {
        if hdesk >= 0 {
            d.sel = hdesk as usize;
            launch_app(g, d, hdesk, true, quit);
        } else if hdock >= 0 {
            d.sel = hdock as usize;
            launch_app(g, d, hdock, true, quit);
        } else if hbar < 0 {
            cur_hide();
            set_sel(g, d, ((d.sel as i32 + 1) % DOCK_SLOTS) as usize);
            cur_show();
        }
        return;
    }

    /* 滚轮: 在桌面循环切换选中的应用（包含台前调度入口） */
    if wheel != 0 {
        let step = if wheel > 0 { DOCK_SLOTS - 1 } else { 1 };
        cur_hide();
        set_sel(g, d, ((d.sel as i32 + step) % DOCK_SLOTS) as usize);
        cur_show();
        return;
    }

    if pressed {
        if hbar >= 0 {
            cur_hide();
            open_menu(g, d, hbar);
            cur_show();
        } else if hdesk >= 0 {
            d.sel = hdesk as usize;
            launch_app(g, d, hdesk, true, quit);
        } else if hdock >= 0 {
            d.sel = hdock as usize;
            launch_app(g, d, hdock, true, quit);
        }
        return;
    }
    if buttons != 0 {
        return;
    }

    if hdock != d.hover_dock {
        cur_hide();
        d.hover_dock = hdock;
        repaint_dock(g, d);
        cur_show();
    }
    if hdesk != d.hover_desk {
        cur_hide();
        let old = d.hover_desk;
        d.hover_desk = hdesk;
        if old >= 0 { repaint_di(g, d, old); }
        if hdesk >= 0 { repaint_di(g, d, hdesk); }
        cur_show();
    }
}

/* ── 台前调度 / 原生 app 输入分发 ─────────────────────────── */
unsafe fn sw_key(g: &Geo, d: &mut Desk, ch: i32, quit: &mut bool) {
    let _ = quit;
    if ch == 27 { sw_close_to(g, d, false); return; }
    if ch == 0x81 || ch == 0x83 {
        if d.sw_sel > 0 { d.sw_sel -= 1; sw_repaint(g, d); }
    } else if ch == 0x82 || ch == 0x84 {
        if d.sw_sel < NAPPS as i32 - 1 { d.sw_sel += 1; sw_repaint(g, d); }
    } else if ch == '\r' as i32 || ch == '\n' as i32 || ch == 32 {
        let ci = d.sw_sel;
        if ci >= 0 && ci < NAPPS as i32 {
            let app = d.sw_order[ci as usize];
            let r = sw_card_rect(g, d, ci);
            d.sw_open = false;
            d.fg = APP_NONE;
            start_launch_anim(g, d, app, r.x, r.y, r.w, r.h, true);
        }
    } else if ch == 127 || ch == 8 || ch == 'q' as i32 || ch == 'Q' as i32 {
        let ci = d.sw_sel;
        sw_close_card(g, d, ci);
    } else if ch == '0' as i32 || ch == 'h' as i32 || ch == 'H' as i32 {
        sw_close_to(g, d, true);
    }
}

unsafe fn sw_mouse(g: &Geo, d: &mut Desk, x: i32, y: i32,
                   buttons: i32, prev: i32, wheel: i32, quit: &mut bool) {
    let _ = quit;
    let left = (buttons & 1) != 0;
    let pressed = left && (prev & 1) == 0;
    let released = !left && (prev & 1) != 0;
    let rpressed = (buttons & 2) != 0 && (prev & 2) == 0;
    if rpressed { sw_close_to(g, d, false); return; }
    if wheel != 0 {
        let dir = if wheel > 0 { -1 } else { 1 };
        let ns = (d.sw_sel + dir + NAPPS as i32) % NAPPS as i32;
        if ns != d.sw_sel { d.sw_sel = ns; sw_repaint(g, d); }
        return;
    }
    if pressed {
        if y >= g.h - 34 && x > g.w / 2 - 130 && x < g.w / 2 + 130 {
            sw_close_to(g, d, true);
            return;
        }
        let ci = sw_card_at(g, d, x, y);
        if ci >= 0 {
            d.sw_drag = ci;
            d.press_y0 = y;
            d.sw_dy = 0;
        } else {
            d.sw_drag = -1;
        }
    }
    if left && d.sw_drag >= 0 {
        let dy = d.press_y0 - y;
        if dy > d.sw_dy + 18 {
            d.sw_dy = dy;
            sw_repaint(g, d);
        }
    }
    if released {
        if d.sw_drag >= 0 {
            let ci = d.sw_drag;
            let dy = d.sw_dy;
            d.sw_drag = -1;
            d.sw_dy = 0;
            if dy > 90 {
                sw_close_card(g, d, ci);
            } else {
                let app = d.sw_order[ci as usize];
                let r = sw_card_rect(g, d, ci);
                d.sw_open = false;
                d.fg = APP_NONE;
                start_launch_anim(g, d, app, r.x, r.y, r.w, r.h, true);
            }
            return;
        }
        /* 点空白：回到桌面 */
        sw_close_to(g, d, true);
        return;
    }
    /* 台前调度里鼠标悬停不搬动卡片（否则点击邻居时卡片先滑到指针下会点错），
 * 只有点击 / 拖动 / 滚轮 / 方向键才改变选中。 */
}

unsafe fn app_mouse(g: &Geo, d: &mut Desk, x: i32, y: i32,
                    buttons: i32, prev: i32, wheel: i32, quit: &mut bool) {
    let _ = quit;
    let app = d.fg;
    if app < 0 || app >= 3 { return; }
    let left = (buttons & 1) != 0;
    let pressed = left && (prev & 1) == 0;
    let released = !left && (prev & 1) != 0;
    let rpressed = (buttons & 2) != 0 && (prev & 2) == 0;

    if rpressed { open_switcher(g, d); return; }

    /* 底部 Home 指示条：点一下回桌面，向上滑打开台前调度 */
    if pressed && y >= g.h - 30 {
        d.press_home = true;
        d.press_y0 = y;
        d.press_x0 = x;
        return;
    }
    if left && d.press_home { return; }
    if released && d.press_home {
        let dy = d.press_y0 - y;
        d.press_home = false;
        if dy > 50 { open_switcher(g, d); } else { start_home_anim(g, d); }
        return;
    }

    if pressed && y < APPBAR_H {
        if x < 98 { start_home_anim(g, d); return; }
        if x > g.w / 2 - 42 && x < g.w / 2 + 42 { open_switcher(g, d); return; }
        if app == APP_NOTES && x >= g.w - 160 && x <= g.w - 88 {
            note_save(d);
            cur_hide(); paint_app(g, d, app); cur_show();
            return;
        }
    }

    if wheel != 0 {
        if app == APP_FILES && d.files_n > 0 {
            let dir = if wheel > 0 { -1 } else { 1 };
            let mut s = d.files_sel + dir;
            if s < 0 { s = d.files_n - 1; }
            if s >= d.files_n { s = 0; }
            d.files_sel = s;
            let list_y = APPBAR_H + 48;
            let mut visible = (g.h - list_y - 46) / 40;
            if visible < 1 { visible = 1; }
            if d.files_sel < d.files_scroll { d.files_scroll = d.files_sel; }
            if d.files_sel >= d.files_scroll + visible { d.files_scroll = d.files_sel - visible + 1; }
            cur_hide(); paint_app(g, d, app); cur_show();
        }
        return;
    }

    if pressed {
        if app == APP_FILES {
            let mut goto_note = false;
            files_click(g, d, x, y, &mut goto_note);
            if goto_note { d.fg = APP_NOTES; }
            cur_hide(); paint_app(g, d, d.fg); cur_show();
        } else if app == APP_CALC {
            calc_click(g, d, x, y);
            cur_hide(); paint_app(g, d, app); cur_show();
        }
    }
}

unsafe fn app_key(g: &Geo, d: &mut Desk, ch: i32) {
    let app = d.fg;
    if app < 0 || app >= 3 { return; }
    if ch == 27 { start_home_anim(g, d); return; }
    if ch == 9 { open_switcher(g, d); return; }
    let mut goto_note = false;
    match app {
        x if x == APP_FILES => files_key(g, d, ch, &mut goto_note),
        x if x == APP_NOTES => {
            if ch == 19 { note_save(d); }       /* Ctrl+S (若终端层能传进来) */
            else { note_key(d, ch); }
        }
        x if x == APP_CALC => {
            if ch > 0 && ch < 256 { calc_press(d, ch as u8); }
        }
        _ => {}
    }
    if goto_note { d.fg = APP_NOTES; }
    cur_hide();
    paint_app(g, d, d.fg);
    cur_show();
}

#[no_mangle]
pub unsafe extern "C" fn wjz_desktop_run() {
    let mut w = 1024i32;
    let mut h = 768i32;
    wjz_ui_size(&mut w, &mut h);
    if w <= 0 || h <= 0 {
        w = 1024;
        h = 768;
    }
    SW = w;
    SH = h;
    let g = geo(w, h);

    wjz_ui_enter();

    let mut d = Desk {
        sel: 0,
        hover_dock: -1,
        hover_desk: -1,
        menu_open: -1,
        hover_item: -1,
        win: WIN_NONE,
        last_mx: w / 2,
        last_my: h / 2,
        ctx_open: false,
        ctx_x: 0,
        ctx_y: 0,
        ctx_hover: -1,
        fg: APP_NONE,
        running: [false; NAPPS],
        used_tick: [0; NAPPS],
        use_seq: 0,
        sw_open: false,
        sw_sel: 0,
        sw_order: [0, 1, 2, 3, 4, 5],
        sw_prev: APP_NONE,
        sw_t0: 0,
        sw_drag: -1,
        sw_dy: 0,
        anim: 0,
        anim_app: APP_NONE,
        anim_t0: 0,
        anim_dur: 320,
        ax0: 0, ay0: 0, aw0: 0, ah0: 0,
        ax1: 0, ay1: 0, aw1: 0, ah1: 0,
        anim_from_sw: false,
        anim_exit: false,
        anim_px: 0, anim_py: 0, anim_pw: 0, anim_ph: 0,
        anim_last: 0,
        anim_frame: 0, anim_frames: 5,
        press_home: false,
        press_y0: 0,
        press_x0: 0,
        drag_dy: 0,
        files_sel: 0,
        files_scroll: 0,
        files_n: 0,
        files_msg: [0; 64],
        note_dirty: false,
        note_status: [0; 64],
        note_status_t: 0,
        calc_cur: 0,
        calc_acc: 0,
        calc_op: 0,
        calc_fresh: true,
        calc_err: false,
    };

    cur_hide();
    paint_all(&g, &d);
    wjz_ui_home_save();
    cur_show();

    let mut last_min = minute_id(&read_clock());
    let mut prev_buttons = 0i32;
    let mut quit = false;

    while !quit {
        let mut t = 0i32;
        let mut key = 0u32;
        let mut ch = 0i32;
        let mut x = 0i32;
        let mut y = 0i32;
        let mut buttons = 0i32;
        let mut wheel = 0i32;
        let timeout = if d.anim != 0 { 4 } else { 110 };
        let rc = wjz_ui_poll(timeout, &mut t, &mut key, &mut ch, &mut x, &mut y,
                             &mut buttons, &mut wheel);
        let _ = key;
        if rc == 0 && d.anim == 0 {
            if t == 0 {
                if d.sw_open {
                    sw_key(&g, &mut d, ch, &mut quit);
                } else if d.fg >= 0 && d.fg < 3 {
                    app_key(&g, &mut d, ch);
                } else {
                    handle_key(&g, &mut d, ch, &mut quit);
                }
            } else {
                d.last_mx = x;
                d.last_my = y;
                if d.sw_open {
                    sw_mouse(&g, &mut d, x, y, buttons, prev_buttons, wheel, &mut quit);
                } else if d.fg >= 0 && d.fg < 3 {
                    app_mouse(&g, &mut d, x, y, buttons, prev_buttons, wheel, &mut quit);
                } else {
                    handle_mouse(&g, &mut d, x, y, buttons, prev_buttons, wheel, &mut quit);
                }
                prev_buttons = buttons;
            }
        } else if rc == 0 && t != 0 {
            /* 动画期间只同步鼠标按键状态，防止残留按下沿 */
            prev_buttons = buttons;
        }

        if d.anim != 0 {
            update_anim(&g, &mut d, &mut quit);
        }

        /* 分钟变了: 只在桌面空闲时刷新菜单栏时钟 */
        let ck = read_clock();
        let mid = minute_id(&ck);
        if mid != last_min {
            last_min = mid;
            if d.anim == 0 && !d.sw_open && d.fg == APP_NONE &&
               d.win == WIN_NONE && d.menu_open < 0 && !d.ctx_open {
                cur_hide();
                paint_menubar(&g, &d, &ck);
                cur_show();
            }
        }
    }

    wjz_ui_leave();
}