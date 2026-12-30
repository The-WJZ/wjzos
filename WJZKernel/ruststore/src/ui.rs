//! ui.rs —— 所有图形应用共用的 UI 工具包（no_std，不分配）。
//!
//! 只包含与具体业务无关的绘制原语、几何结构、时钟与通用应用顶栏。
//! 桌面壳、原生应用、应用商店 GUI 都只依赖这里和 ffi.rs。

use crate::apps::APPS;
use crate::ffi::*;

/* ── 屏幕尺寸（进入桌面时设置，剪裁用） ───────────────────── */
pub(crate) static mut SW: i32 = 1024;
pub(crate) static mut SH: i32 = 768;

/* ── 配色 ─────────────────────────────────────────────────── */
pub(crate) const WHITE: u32 = 0xFFFFFF;
pub(crate) const INK: u32 = 0x1B1D24;
pub(crate) const SUBINK: u32 = 0x676C7A;
pub(crate) const VALINK: u32 = 0x252831;
pub(crate) const ACCENT: u32 = 0x1E6BFF;

/* ── 共享文案（NUL 结尾，直接喂 C） ───────────────────────── */
pub(crate) const T_HOME: &[u8] = "桌面\0".as_bytes();
pub(crate) const T_SAVE: &[u8] = "保存\0".as_bytes();
pub(crate) const T_CC: &[u8] = "控制中心\0".as_bytes();

pub(crate) const WDAY: [&[u8]; 7] = [
    "周四".as_bytes(), "周五".as_bytes(), "周六".as_bytes(),
    "周日".as_bytes(), "周一".as_bytes(), "周二".as_bytes(), "周三".as_bytes(),
];

/* ── 小数学 ───────────────────────────────────────────────── */
pub(crate) fn imin(a: i32, b: i32) -> i32 { if a < b { a } else { b } }
pub(crate) fn imax(a: i32, b: i32) -> i32 { if a > b { a } else { b } }

pub(crate) fn isqrt(v: i32) -> i32 {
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

pub(crate) fn mix(a: u32, b: u32, t: i32, total: i32) -> u32 {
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

pub(crate) fn sin_deg(d: i32) -> i32 {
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
pub(crate) struct SBuf {
    pub(crate) b: [u8; 80],
    pub(crate) n: usize,
}
impl SBuf {
    pub(crate) fn new() -> SBuf { SBuf { b: [0u8; 80], n: 0 } }
    pub(crate) fn ch(&mut self, c: u8) {
        if self.n + 1 < self.b.len() {
            self.b[self.n] = c;
            self.n += 1;
            self.b[self.n] = 0;
        }
    }
    pub(crate) fn s(&mut self, s: &[u8]) {
        for &c in s { self.ch(c); }
    }
    pub(crate) fn i(&mut self, v: i32, minw: usize) {
        let mut tmp = [0u8; 12];
        let mut k = 0usize;
        let neg = v < 0;
        let mut u = if neg { -(v as i64) } else { v as i64 };
        if u == 0 { tmp[0] = b'0'; k = 1; }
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
    pub(crate) fn p(&self) -> *const u8 { self.b.as_ptr() }
    pub(crate) fn tw(&self) -> i32 {
        unsafe { wjz_ui_text_w(self.b.as_ptr(), 1) }
    }
}

pub(crate) fn zlen_buf(b: &[u8]) -> usize {
    let mut n = 0usize;
    while n < b.len() && b[n] != 0 { n += 1; }
    n
}

pub(crate) fn put_msg(dst: &mut [u8], s: &[u8]) {
    if dst.is_empty() { return; }
    let n = if s.len() >= dst.len() { dst.len() - 1 } else { s.len() };
    dst[..n].copy_from_slice(&s[..n]);
    dst[n] = 0;
}

pub(crate) unsafe fn cstr_bytes<'a>(p: *const u8) -> &'a [u8] {
    if p.is_null() { return b""; }
    let mut n = 0usize;
    while n < 128 && *p.add(n) != 0 { n += 1; }
    core::slice::from_raw_parts(p, n)
}

/* ── 时钟 ─────────────────────────────────────────────────── */
#[derive(Clone, Copy)]
pub(crate) struct Clock {
    pub(crate) y: i32,
    pub(crate) mo: i32,
    pub(crate) d: i32,
    pub(crate) wd: i32,
    pub(crate) hh: i32,
    pub(crate) mi: i32,
    pub(crate) tz: i32,
}

pub(crate) fn read_clock() -> Clock {
    let (mut y, mut mo, mut d, mut wd, mut hh, mut mm, mut tz) = (0, 0, 0, 0, 0, 0, 0);
    unsafe { wjz_desk_time(&mut y, &mut mo, &mut d, &mut wd, &mut hh, &mut mm, &mut tz); }
    Clock { y, mo, d, wd, hh, mi: mm, tz }
}

pub(crate) fn minute_id(c: &Clock) -> i64 {
    (c.y as i64) * 100_000_000 + (c.mo as i64) * 1_000_000 + (c.d as i64) * 10_000
        + (c.hh as i64) * 100 + (c.mi as i64)
}

pub(crate) fn clock_buf(c: &Clock) -> SBuf {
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

pub(crate) unsafe fn clock_hm(c: &Clock, out: &mut [u8; 16]) {
    out[0] = b'0' + ((c.hh / 10) % 10) as u8;
    out[1] = b'0' + (c.hh % 10) as u8;
    out[2] = b':';
    out[3] = b'0' + ((c.mi / 10) % 10) as u8;
    out[4] = b'0' + (c.mi % 10) as u8;
    out[5] = 0;
}

/* ── 几何 ─────────────────────────────────────────────────── */
pub(crate) const APPBAR_H: i32 = 46;

#[derive(Clone, Copy)]
pub(crate) struct Geo {
    pub(crate) w: i32,
    pub(crate) h: i32,
    pub(crate) mb: i32,       /* 菜单栏高度 */
    pub(crate) horizon: i32,  /* 地平线 y */
    pub(crate) dock_x: i32,
    pub(crate) dock_y: i32,
    pub(crate) dock_w: i32,
    pub(crate) dock_h: i32,
}

pub(crate) fn geo(w: i32, h: i32) -> Geo {
    let big = h >= 600;
    let mb = if big { 28 } else { 24 };
    let dock_w = crate::apps::DOCK_SLOTS * crate::apps::SLOT + 2 * crate::apps::DOCK_PAD;
    let dock_h = if big { crate::apps::DOCK_H } else { 60 };
    let dock_x = (w - dock_w) / 2;
    let dock_y = h - if big { 14 } else { 8 } - dock_h;
    let horizon = h * 62 / 100;
    Geo { w, h, mb, horizon, dock_x, dock_y, dock_w, dock_h }
}

#[derive(Clone, Copy)]
pub(crate) struct CardRect { pub(crate) x: i32, pub(crate) y: i32, pub(crate) w: i32, pub(crate) h: i32 }

pub(crate) fn in_rect(r: &CardRect, x: i32, y: i32) -> bool {
    x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h
}

pub(crate) fn rects_overlap(ax: i32, ay: i32, aw: i32, ah: i32,
                            bx: i32, by: i32, bw: i32, bh: i32) -> bool {
    ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah
}

/* ── 绘制原语（都带屏幕剪裁） ─────────────────────────────── */
pub(crate) unsafe fn fill(x: i32, y: i32, w: i32, h: i32, c: u32) {
    if w <= 0 || h <= 0 { return; }
    let sw = SW; let sh = SH;
    let mut x0 = x; let mut y0 = y;
    let mut x1 = x + w; let mut y1 = y + h;
    if x0 < 0 { x0 = 0; }
    if y0 < 0 { y0 = 0; }
    if x1 > sw { x1 = sw; }
    if y1 > sh { y1 = sh; }
    if x1 <= x0 || y1 <= y0 { return; }
    wjz_ui_fill(x0, y0, x1 - x0, y1 - y0, c);
}

pub(crate) unsafe fn blend(x: i32, y: i32, w: i32, h: i32, c: u32, a: i32) {
    if w <= 0 || h <= 0 || a <= 0 { return; }
    let sw = SW; let sh = SH;
    let mut x0 = x; let mut y0 = y;
    let mut x1 = x + w; let mut y1 = y + h;
    if x0 < 0 { x0 = 0; }
    if y0 < 0 { y0 = 0; }
    if x1 > sw { x1 = sw; }
    if y1 > sh { y1 = sh; }
    if x1 <= x0 || y1 <= y0 { return; }
    wjz_ui_blend(x0, y0, x1 - x0, y1 - y0, c, a);
}

pub(crate) unsafe fn blend_clip(x: i32, y: i32, w: i32, h: i32, c: u32, a: i32, cx0: i32, cx1: i32) {
    let mut a0 = x;
    let mut b0 = x + w;
    if a0 < cx0 { a0 = cx0; }
    if b0 > cx1 { b0 = cx1; }
    if b0 > a0 { blend(a0, y, b0 - a0, h, c, a); }
}

fn rr_dx(i: i32, h: i32, r: i32) -> i32 {
    if r <= 0 { return 0; }
    let mut dy = -1i32;
    if i < r { dy = r - 1 - i; }
    else if i >= h - r { dy = i - (h - r); }
    if dy < 0 { return 0; }
    let v = r * r - dy * dy;
    if v <= 0 { r } else { r - isqrt(v) }
}

pub(crate) unsafe fn rrect_grad(x: i32, y: i32, w: i32, h: i32, r: i32, ct: u32, cb: u32) {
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

pub(crate) unsafe fn blend_rrect(x: i32, y: i32, w: i32, h: i32, r: i32, c: u32, a: i32) {
    if w <= 0 || h <= 0 { return; }
    let rr = if r * 2 > h { h / 2 } else if r * 2 > w { w / 2 } else { r };
    let mut i = 0i32;
    while i < h {
        let dx = rr_dx(i, h, rr);
        if w - 2 * dx > 0 { blend(x + dx, y + i, w - 2 * dx, 1, c, a); }
        i += 1;
    }
}

pub(crate) unsafe fn disc(cx: i32, cy: i32, r: i32, c: u32) {
    if r <= 0 { return; }
    let mut dy = -r;
    while dy <= r {
        let half = isqrt(r * r - dy * dy);
        fill(cx - half, cy + dy, 2 * half + 1, 1, c);
        dy += 1;
    }
}

pub(crate) unsafe fn circle_blend(g: &Geo, cx: i32, cy: i32, r: i32, c: u32, a: i32,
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

pub(crate) unsafe fn txt(x: i32, y: i32, s: &[u8], scale: i32, col: u32) {
    if x < 0 || y < 0 { return; }
    wjz_ui_text_tr(x, y, s.as_ptr(), scale, col);
}

pub(crate) unsafe fn txt_p(x: i32, y: i32, p: *const u8, scale: i32, col: u32) {
    if x < 0 || y < 0 || p.is_null() { return; }
    wjz_ui_text_tr(x, y, p, scale, col);
}

pub(crate) unsafe fn txt_w(s: &[u8], scale: i32) -> i32 {
    wjz_ui_text_w(s.as_ptr(), scale)
}

pub(crate) unsafe fn txt_sh(x: i32, y: i32, s: &[u8], scale: i32, fg: u32, sh: u32) {
    txt(x + 1, y + 1, s, scale, sh);
    txt(x, y, s, scale, fg);
}

pub(crate) unsafe fn txt_b(x: i32, y: i32, s: &[u8], scale: i32, fg: u32) {
    txt(x, y, s, scale, fg);
    txt(x + 1, y, s, scale, fg);
}

pub(crate) unsafe fn cur_hide() { wjz_ui_cursor(0, 0, 0); }
pub(crate) unsafe fn cur_show() { wjz_ui_cursor(1, 0, 0); }

pub(crate) unsafe fn draw_home_indicator(g: &Geo, dark: bool) {
    let w = 134;
    let x = (g.w - w) / 2;
    let y = g.h - 9;
    if dark {
        blend_rrect(x, y, w, 5, 2, WHITE, 215);
    } else {
        blend_rrect(x, y, w, 5, 2, 0x1A1D26, 105);
    }
}

/* ── 应用顶栏与通用按钮 ───────────────────────────────────── */
pub(crate) fn appbar_cc_rect(g: &Geo) -> CardRect {
    CardRect { x: g.w - 146, y: 9, w: 82, h: 28 }
}

pub(crate) fn appbar_save_rect(g: &Geo) -> CardRect {
    CardRect { x: g.w - 224, y: 9, w: 68, h: 28 }
}

pub(crate) unsafe fn draw_appbar(g: &Geo, title: &[u8], dark: bool, clock: &Clock, save_btn: bool) {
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

    /* 台前调度入口已停用：应用顶栏不再绘制中间的「···」按钮 */

    /* 保存按钮（备忘录） */
    if save_btn {
        let sr = appbar_save_rect(g);
        rrect_grad(sr.x, sr.y, sr.w, sr.h, 9, 0xFFB63C, 0xE88E08);
        let tw = txt_w(T_SAVE, 1);
        txt(sr.x + (sr.w - tw) / 2, sr.y + 6, T_SAVE, 1, WHITE);
    }

    /* 控制中心按钮：打开软件后出现，管理当前/后台软件 */
    let cr = appbar_cc_rect(g);
    rrect_grad(cr.x, cr.y, cr.w, cr.h, 9, 0x5E6FF0, 0x4450CC);
    let cw = txt_w(T_CC, 1);
    txt(cr.x + (cr.w - cw) / 2, cr.y + 6, T_CC, 1, WHITE);

    /* 时间 */
    let mut hm = [0u8; 16];
    clock_hm(clock, &mut hm);
    let hw = txt_w(&hm, 1);
    txt(g.w - 18 - hw, 15, &hm, 1, sub);
}

/* 应用图标绘制（Dock / 桌面 / 控制中心 / 台前调度共用） */
pub(crate) unsafe fn draw_tile(cx: i32, bottom: i32, size: i32, i: usize) {
    let app = &APPS[i];
    let x = cx - size / 2;
    let y = bottom - size;
    let r = size * 13 / 52;
    blend_rrect(x + size / 18, y + size / 10, size, size, r, 0x050818, 75);
    rrect_grad(x, y, size, size, r, app.top, app.bot);
    blend_rrect(x + size / 10, y + 1, size - size / 5, size / 6, r / 2, WHITE, 36);
    let glyph_h = 16 * app.gscale;
    let gw = txt_w(app.glyph, app.gscale);
    let gx = x + (size - gw) / 2;
    let gy = y + (size - glyph_h) / 2;
    let sh = mix(app.bot, 0x000000, 55, 100);
    txt(gx + 1, gy + 2, app.glyph, app.gscale, sh);
    txt(gx, gy, app.glyph, app.gscale, WHITE);
}