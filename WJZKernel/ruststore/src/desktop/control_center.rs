//! 控制中心 —— 桌面壳的软件会话管理面板（不是应用本身）。
//!
//! 负责展示当前前台软件与后台软件，提供关闭当前/关闭后台/关闭全部/回到桌面，
//! 以及对应的点击与键盘处理。（台前调度入口已停用）

use super::*;

const T_CC_SUB: &[u8] = "前台软件与后台软件管理\0".as_bytes();
const T_CC_BG: &[u8] = "后台软件\0".as_bytes();
const T_CC_NONE: &[u8] = "暂无后台软件\0".as_bytes();
const T_CC_CUR: &[u8] = "当前没有前台软件\0".as_bytes();
const T_CC_FG: &[u8] = "前台运行\0".as_bytes();
const T_CC_PAUSED: &[u8] = "后台运行\0".as_bytes();
const T_CC_CLOSE: &[u8] = "关闭\0".as_bytes();
const T_CC_CLOSE_CUR: &[u8] = "关闭当前软件\0".as_bytes();
const T_CC_CLOSE_ALL: &[u8] = "关闭全部软件\0".as_bytes();
const T_TO_HOME: &[u8] = "回到桌面\0".as_bytes();

fn cc_panel_rect(g: &Geo) -> CardRect {
    let w = if g.w >= 900 { 560 } else if g.w >= 700 { g.w - 120 } else { g.w - 40 };
    let h = if g.h >= 700 { 510 } else if g.h >= 560 { g.h - 60 } else { g.h - 24 };
    CardRect { x: (g.w - w) / 2, y: (g.h - h) / 2 - 4, w, h }
}

fn cc_close_rect(g: &Geo) -> CardRect {
    let p = cc_panel_rect(g);
    CardRect { x: p.x + p.w - 44, y: p.y + 14, w: 28, h: 28 }
}

fn cc_cur_btn_rect(g: &Geo) -> CardRect {
    let p = cc_panel_rect(g);
    CardRect { x: p.x + p.w - 176, y: p.y + 116, w: 142, h: 36 }
}

fn cc_row_btn_rect(g: &Geo, row: i32) -> CardRect {
    let p = cc_panel_rect(g);
    CardRect { x: p.x + p.w - 122, y: p.y + 210 + row * 44, w: 84, h: 30 }
}

/* 台前调度已停用：底部只保留「关闭全部软件」「回到桌面」两个按钮。 */
fn cc_bottom_rects(g: &Geo) -> [CardRect; 2] {
    let p = cc_panel_rect(g);
    let y = p.y + p.h - 58;
    let start = p.x + (p.w - 228) / 2;
    [
        CardRect { x: start, y, w: 124, h: 38 },
        CardRect { x: start + 136, y, w: 92, h: 38 },
    ]
}

unsafe fn cc_bg_apps(d: &Desk, out: &mut [i32; NAPPS]) -> i32 {
    let mut n = 0i32;
    let mut a = 0i32;
    while a < NAPPS as i32 {
        let app = a as usize;
        if d.running[app] && a != d.fg {
            if n < NAPPS as i32 { out[n as usize] = a; n += 1; }
        }
        a += 1;
    }
    n
}

pub(super) unsafe fn paint_cc(g: &Geo, d: &Desk) {
    wjz_ui_dim(0, 0, g.w, g.h, 1, 3);
    let p = cc_panel_rect(g);
    blend_rrect(p.x - 8, p.y + 10, p.w + 16, p.h + 16, 30, 0x000000, 120);
    blend_rrect(p.x - 1, p.y - 1, p.w + 2, p.h + 2, 27, WHITE, 75);
    rrect_grad(p.x, p.y, p.w, p.h, 26, 0x242C50, 0x131831);
    blend_rrect(p.x + 2, p.y + 2, p.w - 4, 56, 24, WHITE, 12);

    let tw = txt_w(T_CC, 3);
    txt_b(p.x + (p.w - tw) / 2, p.y + 18, T_CC, 3, WHITE);
    let sw = txt_w(T_CC_SUB, 1);
    txt(p.x + (p.w - sw) / 2, p.y + 72, T_CC_SUB, 1, 0xAEB9D8);

    /* 关闭面板 */
    let cb = cc_close_rect(g);
    rrect_grad(cb.x, cb.y, cb.w, cb.h, 9, 0x3D486F, 0x2B3356);
    let xw = txt_w(b"x\0", 1);
    txt(cb.x + (cb.w - xw) / 2, cb.y + 6, b"x\0", 1, WHITE);

    /* 当前前台软件 */
    let app = d.fg;
    rrect_grad(p.x + 24, p.y + 102, p.w - 48, 64, 16, 0x323E68, 0x242D52);
    if app >= 0 && app < NAPPS as i32 {
        draw_tile(p.x + 64, p.y + 156, 40, app as usize);
        txt(p.x + 90, p.y + 104, APPS[app as usize].name, 2, WHITE);
        let tag_w = txt_w(T_CC_FG, 1) + 18;
        rrect_grad(p.x + 90, p.y + 136, tag_w, 20, 10, 0x2BB56A, 0x1D8F52);
        txt(p.x + 99, p.y + 138, T_CC_FG, 1, WHITE);
        let br = cc_cur_btn_rect(g);
        rrect_grad(br.x, br.y, br.w, br.h, 10, 0xF06C6C, 0xCA3E3E);
        let lw = txt_w(T_CC_CLOSE_CUR, 1);
        txt(br.x + (br.w - lw) / 2, br.y + 10, T_CC_CLOSE_CUR, 1, WHITE);
    } else {
        let lw = txt_w(T_CC_CUR, 1);
        txt(p.x + (p.w - lw) / 2, p.y + 126, T_CC_CUR, 1, 0xAEB9D8);
    }

    /* 后台软件列表 */
    txt_b(p.x + 28, p.y + 180, T_CC_BG, 1, 0xEAF0FF);
    blend(p.x + 28, p.y + 199, p.w - 56, 1, WHITE, 38);
    let mut rows = [0i32; NAPPS];
    let nr = cc_bg_apps(d, &mut rows);
    if nr == 0 {
        let nw = txt_w(T_CC_NONE, 1);
        txt(p.x + (p.w - nw) / 2, p.y + 250, T_CC_NONE, 1, 0x8D99B8);
    } else {
        let mut r = 0i32;
        while r < nr {
            let a = rows[r as usize];
            let ry = p.y + 206 + r * 44;
            blend_rrect(p.x + 24, ry, p.w - 48, 38, 11, WHITE, 15);
            draw_tile(p.x + 44, ry + 33, 32, a as usize);
            txt(p.x + 72, ry + 11, APPS[a as usize].name, 1, WHITE);
            txt(p.x + 250, ry + 11, T_CC_PAUSED, 1, 0xF2B74B);
            let rb = cc_row_btn_rect(g, r);
            rrect_grad(rb.x, rb.y, rb.w, rb.h, 8, 0xE86969, 0xBC3D3D);
            let lw = txt_w(T_CC_CLOSE, 1);
            txt(rb.x + (rb.w - lw) / 2, rb.y + 7, T_CC_CLOSE, 1, WHITE);
            r += 1;
        }
    }

    /* 底部操作：台前调度入口已停用，只保留关闭全部 / 回到桌面 */
    let brs = cc_bottom_rects(g);
    let labels: [&[u8]; 2] = [T_CC_CLOSE_ALL, T_TO_HOME];
    let mut i = 0usize;
    while i < 2 {
        let r = brs[i];
        if i == 0 {
            rrect_grad(r.x, r.y, r.w, r.h, 11, 0xE96A6A, 0xBF4040);
        } else {
            rrect_grad(r.x, r.y, r.w, r.h, 11, 0x45527C, 0x2F385B);
        }
        let lw = txt_w(labels[i], 1);
        txt(r.x + (r.w - lw) / 2, r.y + 11, labels[i], 1, WHITE);
        i += 1;
    }
}

pub(super) unsafe fn open_cc(g: &Geo, d: &mut Desk) {
    if d.cc_open { return; }
    if d.menu_open >= 0 { close_menu(g, d); }
    if d.ctx_open { close_ctx(g, d); }
    d.cc_open = true;
    cur_hide();
    wjz_ui_bg_save();
    paint_cc(g, d);
    cur_show();
}

unsafe fn cc_close_panel(g: &Geo, d: &mut Desk) {
    let _ = g;
    if !d.cc_open { return; }
    d.cc_open = false;
    cur_hide();
    wjz_ui_bg_restore();
    cur_show();
}

unsafe fn cc_leave_to_home(g: &Geo, d: &mut Desk) {
    d.cc_open = false;
    d.fg = APP_NONE;
    d.sw_prev = APP_NONE;
    cur_hide();
    if wjz_ui_home_restore() != 0 {
        paint_all(g, d);
    }
    let ck = read_clock();
    paint_menubar(g, d, &ck);
    wjz_ui_home_save();
    cur_show();
}

unsafe fn cc_close_current(g: &Geo, d: &mut Desk) {
    let app = d.fg;
    if app >= 0 && app < NAPPS as i32 {
        kill_app(app);
        d.running[app as usize] = false;
        d.used_tick[app as usize] = 0;
    }
    cc_leave_to_home(g, d);
}

unsafe fn cc_close_bg_app(g: &Geo, d: &mut Desk, app: i32) {
    if app >= 0 && app < NAPPS as i32 {
        kill_app(app);
        d.running[app as usize] = false;
        d.used_tick[app as usize] = 0;
    }
    cur_hide();
    wjz_ui_bg_restore();
    paint_cc(g, d);
    cur_show();
}

unsafe fn cc_close_all(g: &Geo, d: &mut Desk) {
    let mut i = 0usize;
    while i < NAPPS {
        kill_app(i as i32);
        d.running[i] = false;
        d.used_tick[i] = 0;
        i += 1;
    }
    cc_leave_to_home(g, d);
}

unsafe fn cc_to_stage(g: &Geo, d: &mut Desk) {
    d.cc_open = false;
    open_switcher(g, d);
}

unsafe fn cc_to_home_anim(g: &Geo, d: &mut Desk) {
    d.cc_open = false;
    start_home_anim(g, d);
}

pub(super) unsafe fn cc_key(g: &Geo, d: &mut Desk, ch: i32) {
    if ch == 27 || ch == 9 {
        cc_close_panel(g, d);
    }
}

pub(super) unsafe fn cc_mouse(g: &Geo, d: &mut Desk, x: i32, y: i32,
                   buttons: i32, prev: i32) {
    let left = (buttons & 1) != 0;
    let pressed = left && (prev & 1) == 0;
    let rpressed = (buttons & 2) != 0 && (prev & 2) == 0;
    if rpressed { cc_close_panel(g, d); return; }
    if !pressed { return; }

    let p = cc_panel_rect(g);
    if in_rect(&cc_close_rect(g), x, y) || !in_rect(&p, x, y) {
        cc_close_panel(g, d);
        return;
    }
    if d.fg >= 0 && d.fg < NAPPS as i32 && in_rect(&cc_cur_btn_rect(g), x, y) {
        cc_close_current(g, d);
        return;
    }
    let mut rows = [0i32; NAPPS];
    let nr = cc_bg_apps(d, &mut rows);
    let mut r = 0i32;
    while r < nr {
        if in_rect(&cc_row_btn_rect(g, r), x, y) {
            cc_close_bg_app(g, d, rows[r as usize]);
            return;
        }
        r += 1;
    }
    let brs = cc_bottom_rects(g);
    if in_rect(&brs[0], x, y) { cc_close_all(g, d); return; }
    if in_rect(&brs[1], x, y) { cc_to_home_anim(g, d); return; }
}
