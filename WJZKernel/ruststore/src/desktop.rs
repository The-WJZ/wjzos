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
                   x: *mut i32, y: *mut i32, down: *mut i32) -> i32;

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

#[derive(Clone, Copy)]
struct MItem {
    label: &'static [u8],
    act: i32,
}
const NUL: &[u8] = "\0".as_bytes();
const SEP: MItem = MItem { label: NUL, act: A_NONE };

const MENU0: [MItem; 7] = [
    MItem { label: "关于本机\0".as_bytes(), act: A_ABOUT },
    SEP,
    MItem { label: "打开应用商店\0".as_bytes(), act: A_STORE },
    MItem { label: "打开系统设置\0".as_bytes(), act: A_SETTINGS },
    SEP,
    MItem { label: "回到命令行\0".as_bytes(), act: A_TERMINAL },
    MItem { label: "重新绘制桌面\0".as_bytes(), act: A_REPAINT },
];
const MENU1: [MItem; 5] = [
    MItem { label: "打开应用商店\0".as_bytes(), act: A_STORE },
    MItem { label: "打开系统设置\0".as_bytes(), act: A_SETTINGS },
    MItem { label: "打开终端\0".as_bytes(), act: A_TERMINAL },
    SEP,
    MItem { label: "回到命令行\0".as_bytes(), act: A_TERMINAL },
];
const MENU2: [MItem; 2] = [
    MItem { label: "重新绘制桌面\0".as_bytes(), act: A_REPAINT },
    MItem { label: "选回应用商店\0".as_bytes(), act: A_DEFAULT },
];
const MENU3: [MItem; 2] = [
    MItem { label: "键盘快捷键\0".as_bytes(), act: A_KEYS },
    MItem { label: "关于本机\0".as_bytes(), act: A_ABOUT },
];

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

/* ── 应用 ─────────────────────────────────────────────────── */
#[derive(Clone, Copy)]
struct AppDef {
    name: &'static [u8],
    glyph: &'static [u8],
    gscale: i32,
    top: u32,
    bot: u32,
}
const APPS: [AppDef; 3] = [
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
    let dock_w = 3 * SLOT + 2 * DOCK_PAD;
    let dock_h = if big { DOCK_H } else { 60 };
    let dock_x = (w - dock_w) / 2;
    let dock_y = h - if big { 14 } else { 8 } - dock_h;
    let horizon = h * 62 / 100;
    Geo { w, h, mb, horizon, dock_x, dock_y, dock_w, dock_h }
}

struct Desk {
    sel: usize,        /* 0=商店 1=设置 2=终端 */
    hover_dock: i32,
    hover_desk: i32,
    menu_open: i32,    /* -1 关闭, 0..3 菜单序号 */
    hover_item: i32,   /* 下拉里高亮的可点项序号 (-1 无) */
    win: i32,          /* WIN_* */
    last_mx: i32,
    last_my: i32,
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

unsafe fn draw_tooltip(g: &Geo, app: usize) {
    let name = APPS[app].name;
    let tw = txt_w(name, 1);
    let w = tw + 18;
    let h = 24;
    let cx = g.dock_x + DOCK_PAD + SLOT / 2 + app as i32 * SLOT;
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
    while i < 3 {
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
        draw_tile(cx, bottom, size, i);
        if selected {
            let dx = cx - 3;
            blend(dx, g.dock_y + g.dock_h - 6, 6, 1, WHITE, 225);
            blend(dx + 1, g.dock_y + g.dock_h - 5, 4, 1, WHITE, 225);
        }
        i += 1;
    }
    if d.hover_dock >= 0 && d.hover_dock < 3 {
        draw_tooltip(g, d.hover_dock as usize);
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
    let y = g.mb + 24 + i * DI_STEP;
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
    if i < 0 || i >= 3 { return; }
    let (tx, ty) = di_pos(g, i);
    paint_wall_rect(g, tx - 14, ty - 12, DI_TILE + 28, DI_TILE + 60);
    draw_desktop_icon(g, d, i as usize);
}

fn dock_hit(g: &Geo, x: i32, y: i32) -> i32 {
    if y < g.dock_y - 6 || y > g.h { return -1; }
    let left = g.dock_x + DOCK_PAD - 4;
    let right = g.dock_x + DOCK_PAD + 3 * SLOT + 4;
    if x < left || x >= right { return -1; }
    let rel = x - (g.dock_x + DOCK_PAD);
    if rel < 0 { return 0; }
    let i = rel / SLOT;
    if i >= 3 { 2 } else { i }
}

fn di_hit(g: &Geo, x: i32, y: i32) -> i32 {
    let mut i = 0i32;
    while i < 3 {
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
    d.menu_open = j;
    d.hover_item = -1;
    let ck = read_clock();
    paint_menubar(g, d, &ck);
    draw_drop(g, d);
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
 *  窗口（关于本机 / 键盘快捷键）
 * ═══════════════════════════════════════════════════════════ */
fn win_rect(g: &Geo, kind: i32) -> (i32, i32, i32, i32) {
    let ww = imin(g.w - 80, 440);
    let mut wh = if kind == WIN_ABOUT { 356 } else { 300 };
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
    const ROWS: [(&[u8], &[u8]); 6] = [
        ("← →  Tab\0".as_bytes(), "切换选中的应用\0".as_bytes()),
        ("Enter / 空格\0".as_bytes(), "打开选中的应用\0".as_bytes()),
        ("1  2  3\0".as_bytes(), "直接选中对应应用\0".as_bytes()),
        ("Esc\0".as_bytes(), "关闭菜单或窗口\0".as_bytes()),
        ("鼠标单击\0".as_bytes(), "点桌面图标或 Dock 图标\0".as_bytes()),
        ("菜单栏\0".as_bytes(), "点左侧菜单打开下拉项\0".as_bytes()),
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
    if d.menu_open >= 0 {
        close_menu(g, d);
    }
    d.win = kind;
    let ck = read_clock();
    if kind == WIN_ABOUT {
        draw_about(g, &ck);
    } else {
        draw_keys(g);
    }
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
    while i < 3 {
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
 *  整屏绘制 / 动作 / 事件
 * ═══════════════════════════════════════════════════════════ */
unsafe fn paint_all(g: &Geo, d: &Desk) {
    paint_wall_rect(g, 0, 0, g.w, g.h);
    let mut i = 0usize;
    while i < 3 {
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
}

unsafe fn set_sel(g: &Geo, d: &mut Desk, i: usize) {
    if i == d.sel { return; }
    d.sel = i;
    repaint_dock(g, d);
}

/* 启动应用: 0=商店 1=设置 2=终端(退出桌面回命令行) */
unsafe fn launch_app(g: &Geo, d: &mut Desk, app: i32, from_mouse: bool, quit: &mut bool) {
    if app == 2 {
        *quit = true;
        return;
    }
    if app == 0 || app == 1 {
        wjz_desk_launch(app);
        /* 应用退出时还原的是它进来前的这一屏，这里整块补一遍最保险 */
        cur_hide();
        paint_all(g, d);
        if from_mouse {
            wjz_ui_cursor(2, d.last_mx, d.last_my);
        } else {
            cur_show();
        }
    }
}

unsafe fn run_action(g: &Geo, d: &mut Desk, act: i32, from_mouse: bool, quit: &mut bool) {
    match act {
        A_ABOUT => open_window(g, d, WIN_ABOUT),
        A_KEYS => open_window(g, d, WIN_KEYS),
        A_STORE => launch_app(g, d, 0, from_mouse, quit),
        A_SETTINGS => launch_app(g, d, 1, from_mouse, quit),
        A_TERMINAL => *quit = true,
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
    if ch == 0x81 || ch == 0x83 {
        cur_hide();
        set_sel(g, d, (d.sel + 2) % 3);
        cur_show();
    } else if ch == 0x82 || ch == 0x84 || ch == 9 {
        cur_hide();
        set_sel(g, d, (d.sel + 1) % 3);
        cur_show();
    } else if ch == '\r' as i32 || ch == '\n' as i32 || ch == 32 {
        launch_app(g, d, d.sel as i32, false, quit);
    } else if ch >= '1' as i32 && ch <= '3' as i32 {
        let i = (ch - '1' as i32) as usize;
        cur_hide();
        set_sel(g, d, i);
        cur_show();
    }
}

unsafe fn handle_mouse(g: &Geo, d: &mut Desk, x: i32, y: i32,
                       down: i32, prev_down: i32, quit: &mut bool) {
    d.last_mx = x;
    d.last_my = y;
    let pressed = down == 1 && prev_down == 0;

    /* 1) 窗口在最前 */
    if d.win != WIN_NONE {
        if pressed {
            let (wx, wy, ww, wh) = win_rect(g, d.win);
            let in_close = x >= wx + 10 && x <= wx + 76 && y >= wy + 6 && y <= wy + 30;
            let inside = x >= wx && x < wx + ww && y >= wy && y < wy + wh;
            if in_close || !inside {
                cur_hide();
                close_window(g, d);
                cur_show();
            }
        }
        return;
    }

    /* 2) 菜单展开 */
    if d.menu_open >= 0 {
        let m = d.menu_open;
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
            } else if down == 0 && idx != d.hover_item {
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
        } else if down == 0 && d.hover_item >= 0 {
            d.hover_item = -1;
            cur_hide();
            redraw_drop(g, d);
            cur_show();
        }
        return;
    }

    /* 3) 桌面普通状态 */
    let hbar = if y < g.mb { title_hit(g, x) } else { -1 };
    let hdesk = if hbar < 0 { di_hit(g, x, y) } else { -1 };
    let hdock = if hbar < 0 && hdesk < 0 { dock_hit(g, x, y) } else { -1 };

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
    if down == 1 {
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
    };

    cur_hide();
    paint_all(&g, &d);
    cur_show();

    let mut last_min = minute_id(&read_clock());
    let mut prev_down = 0i32;
    let mut quit = false;

    while !quit {
        let mut t = 0i32;
        let mut key = 0u32;
        let mut ch = 0i32;
        let mut x = 0i32;
        let mut y = 0i32;
        let mut down = 0i32;
        if wjz_ui_read(&mut t, &mut key, &mut ch, &mut x, &mut y, &mut down) != 0 {
            continue;
        }
        let _ = key;

        /* 分钟变了: 只在桌面空闲时刷新菜单栏时钟 */
        let ck = read_clock();
        let mid = minute_id(&ck);
        if mid != last_min {
            last_min = mid;
            if d.win == WIN_NONE && d.menu_open < 0 {
                cur_hide();
                paint_menubar(&g, &d, &ck);
                cur_show();
            }
        }

        if t == 0 {
            handle_key(&g, &mut d, ch, &mut quit);
        } else {
            handle_mouse(&g, &mut d, x, y, down, prev_down, &mut quit);
            prev_down = down;
        }
    }

    wjz_ui_leave();
}