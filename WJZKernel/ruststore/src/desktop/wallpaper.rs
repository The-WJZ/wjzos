//! wallpaper.rs —— 桌面壁纸：暮色天空 + 太阳 + 湖面 + 山峦（纯函数局部可重绘）。

use super::*;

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

pub(super) fn grad_stops(stops: &[(i32, u32)], t: i32) -> u32 {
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

pub(super) fn sky_at(g: &Geo, y: i32) -> u32 {
    grad_stops(&SKY_STOPS, y * 1000 / imax(g.horizon, 1))
}

pub(super) fn water_at(g: &Geo, y: i32) -> u32 {
    let span = g.h - g.horizon;
    if span <= 1 { return 0x0A0F2C; }
    grad_stops(&WATER_STOPS, (y - g.horizon) * 1000 / span)
}

pub(super) fn sun_cx(g: &Geo) -> i32 { g.w * 66 / 100 }
pub(super) fn sun_r(g: &Geo) -> i32 { imax(g.h * 7 / 100, 20) }
pub(super) fn sun_cy(g: &Geo) -> i32 { g.horizon - g.h * 5 / 100 }

/* 山脊高度（地平线以上多少像素） */
pub(super) fn ridge_h(layer: i32, x: i32, g: &Geo) -> i32 {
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

pub(super) unsafe fn draw_stars(g: &Geo, x0: i32, y0: i32, x1: i32, y1: i32) {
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

pub(super) unsafe fn draw_sun(g: &Geo, x0: i32, y0: i32, x1: i32, y1: i32) {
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

pub(super) unsafe fn draw_reflect(g: &Geo, yy: i32, x0: i32, x1: i32) {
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

pub(super) unsafe fn paint_ridge(layer: i32, col: u32, g: &Geo,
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
pub(super) unsafe fn paint_wall_rect(g: &Geo, rx: i32, ry: i32, rw: i32, rh: i32) {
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
