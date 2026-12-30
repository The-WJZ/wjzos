//! chrome.rs —— 桌面壳外观：菜单栏、Dock、桌面图标、下拉菜单、右键菜单、关于/快捷键窗口。

use super::*;

/* ═══════════════════════════════════════════════════════════
 *  菜单栏
 * ═══════════════════════════════════════════════════════════ */
pub(super) fn bar_titles(g: &Geo) -> ([i32; 4], [i32; 4]) {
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

pub(super) fn title_hit(g: &Geo, x: i32) -> i32 {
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
pub(super) unsafe fn draw_wifi(cx: i32, base_y: i32, on: bool) {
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

pub(super) unsafe fn paint_menubar(g: &Geo, d: &Desk, clock: &Clock) {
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


pub(super) unsafe fn draw_sched_tile(cx: i32, bottom: i32, size: i32) {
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

pub(super) unsafe fn draw_tooltip(g: &Geo, slot: i32) {
    let name = if slot >= 0 && (slot as usize) < NAPPS { APPS[slot as usize].name } else { return };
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

pub(super) unsafe fn draw_dock_body(g: &Geo, d: &Desk) {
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

pub(super) unsafe fn repaint_dock(g: &Geo, d: &Desk) {
    let ry = g.dock_y - 58;
    paint_wall_rect(g, g.dock_x - 30, ry, g.dock_w + 60, g.h - ry);
    draw_dock_body(g, d);
}

/* 桌面右侧竖排图标 */
pub(super) fn di_base_pos(g: &Geo, i: i32) -> (i32, i32) {
    let x = g.w - DI_TILE - 44;
    let y = g.mb + 20 + i * 102;
    (x, y)
}

pub(super) fn di_pos(g: &Geo, d: &Desk, i: i32) -> (i32, i32) {
    let (bx, by) = di_base_pos(g, i);
    let idx = if i >= 0 && (i as usize) < NDI { i as usize } else { 0 };
    let mut x = bx + d.di_dx[idx];
    let mut y = by + d.di_dy[idx];
    let max_x = g.w - DI_TILE - 8;
    let max_y = g.dock_y - DI_TILE - 34;
    if x < 8 { x = 8; }
    if x > max_x { x = max_x; }
    if y < g.mb + 8 { y = g.mb + 8; }
    if y > max_y { y = max_y; }
    (x, y)
}

pub(super) unsafe fn draw_desktop_icon(g: &Geo, d: &Desk, i: usize) {
    let (tx, ty) = di_pos(g, d, i as i32);
    if d.hover_desk == i as i32 && d.di_press < 0 {
        blend_rrect(tx - 10, ty - 8, DI_TILE + 20, DI_TILE + 52, 10, WHITE, 32);
    }
    draw_tile(tx + DI_TILE / 2, ty + DI_TILE, DI_TILE, i);
    let name = APPS[i].name;
    let nw = txt_w(name, 1);
    let lx = tx + (DI_TILE - nw) / 2;
    txt_sh(lx, ty + DI_TILE + 8, name, 1, WHITE, 0x231F4A);
}

pub(super) unsafe fn repaint_di(g: &Geo, d: &Desk, i: i32) {
    if i < 0 || i >= NDI as i32 { return; }
    let (tx, ty) = di_pos(g, d, i);
    paint_wall_rect(g, tx - 14, ty - 12, DI_TILE + 28, DI_TILE + 60);
    draw_desktop_icon(g, d, i as usize);
}

pub(super) fn dock_hit(g: &Geo, x: i32, y: i32) -> i32 {
    if y < g.dock_y - 6 || y > g.h { return -1; }
    let left = g.dock_x + DOCK_PAD - 4;
    let right = g.dock_x + DOCK_PAD + DOCK_SLOTS * SLOT + 4;
    if x < left || x >= right { return -1; }
    let rel = x - (g.dock_x + DOCK_PAD);
    if rel < 0 { return 0; }
    let i = rel / SLOT;
    if i >= DOCK_SLOTS { DOCK_SLOTS - 1 } else { i }
}

pub(super) fn di_hit(g: &Geo, d: &Desk, x: i32, y: i32) -> i32 {
    let mut i = 0i32;
    while i < NDI as i32 {
        let (tx, ty) = di_pos(g, d, i);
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
pub(super) struct Drop { pub(super) x: i32, pub(super) y: i32, pub(super) w: i32, pub(super) h: i32 }

pub(super) fn drop_geom(g: &Geo, m: i32) -> Drop {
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
pub(super) fn menu_item_at(g: &Geo, m: i32, x: i32, y: i32) -> i32 {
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

pub(super) unsafe fn draw_drop(g: &Geo, d: &Desk) {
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

pub(super) unsafe fn restore_drop(g: &Geo, dr: &Drop) {
    paint_wall_rect(g, dr.x - 8, dr.y - 6, dr.w + 16, dr.h + 20);
}

pub(super) unsafe fn redraw_drop(g: &Geo, d: &Desk) {
    if d.menu_open < 0 { return; }
    let dr = drop_geom(g, d.menu_open);
    restore_drop(g, &dr);
    draw_drop(g, d);
}

pub(super) unsafe fn open_menu(g: &Geo, d: &mut Desk, j: i32) {
    wjz_ui_dbg(0x40);
    d.menu_open = j;
    d.hover_item = -1;
    let ck = read_clock();
    paint_menubar(g, d, &ck);
    draw_drop(g, d);
    wjz_ui_dbg(0x41);
}

pub(super) unsafe fn switch_menu(g: &Geo, d: &mut Desk, j: i32) {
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

pub(super) unsafe fn close_menu(g: &Geo, d: &mut Desk) {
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
pub(super) fn ctx_geom(g: &Geo, d: &Desk) -> Drop {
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

pub(super) fn ctx_item_at(g: &Geo, d: &Desk, x: i32, y: i32) -> i32 {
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
pub(super) unsafe fn restore_region(g: &Geo, d: &Desk, rx: i32, ry: i32, rw: i32, rh: i32) {
    paint_wall_rect(g, rx, ry, rw, rh);
    let mut i = 0usize;
    while i < NDI {
        let (tx, ty) = di_pos(g, d, i as i32);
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

pub(super) unsafe fn draw_ctx_menu(g: &Geo, d: &Desk) {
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

pub(super) unsafe fn restore_ctx(g: &Geo, d: &Desk) {
    let dr = ctx_geom(g, d);
    restore_region(g, d, dr.x - 8, dr.y - 6, dr.w + 16, dr.h + 20);
}

pub(super) unsafe fn redraw_ctx(g: &Geo, d: &Desk) {
    if !d.ctx_open { return; }
    restore_ctx(g, d);
    draw_ctx_menu(g, d);
}

pub(super) unsafe fn open_ctx(g: &Geo, d: &mut Desk, x: i32, y: i32) {
    d.ctx_open = true;
    d.ctx_x = x;
    d.ctx_y = y;
    d.ctx_hover = -1;
    draw_ctx_menu(g, d);
}

pub(super) unsafe fn close_ctx(g: &Geo, d: &mut Desk) {
    if !d.ctx_open { return; }
    restore_ctx(g, d);
    d.ctx_open = false;
    d.ctx_hover = -1;
}

/* ═══════════════════════════════════════════════════════════
 *  窗口（关于本机 / 键盘快捷键）
 * ═══════════════════════════════════════════════════════════ */
pub(super) fn win_rect(g: &Geo, kind: i32) -> (i32, i32, i32, i32) {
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

pub(super) unsafe fn draw_window_frame(x: i32, y: i32, ww: i32, wh: i32, title: &[u8]) {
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

pub(super) unsafe fn info_row(mid: i32, ry: i32, label: &[u8], val: *const u8) {
    let lw = txt_w(label, 1);
    txt(mid - 14 - lw, ry, label, 1, SUBINK);
    txt_p(mid + 14, ry, val, 1, VALINK);
}

pub(super) unsafe fn draw_about(g: &Geo, clock: &Clock) {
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

pub(super) unsafe fn draw_keys(g: &Geo) {
    let (x, y, ww, wh) = win_rect(g, WIN_KEYS);
    draw_window_frame(x, y, ww, wh, T_KEYS);
    const ROWS: [(&[u8], &[u8]); 8] = [
        ("← →\0".as_bytes(), "桌面切换选中的应用\0".as_bytes()),
        ("Enter / 空格\0".as_bytes(), "打开选中的应用\0".as_bytes()),
        ("1 2 … 6\0".as_bytes(), "直接选中 6 个应用\0".as_bytes()),
        ("Esc\0".as_bytes(), "关闭菜单/窗口；应用内回桌面\0".as_bytes()),
        ("底部 Home 条\0".as_bytes(), "点一下直接回到桌面\0".as_bytes()),
        ("鼠标左键\0".as_bytes(), "点图标、Dock、菜单和按钮\0".as_bytes()),
        ("鼠标右键\0".as_bytes(), "桌面弹出右键菜单\0".as_bytes()),
        ("鼠标中键 / 滚轮\0".as_bytes(), "中键启动图标；滚轮切换选中应用\0".as_bytes()),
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

pub(super) unsafe fn open_window(g: &Geo, d: &mut Desk, kind: i32) {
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

pub(super) unsafe fn close_window(g: &Geo, d: &mut Desk) {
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
        let (tx, ty) = di_pos(g, d, i as i32);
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
