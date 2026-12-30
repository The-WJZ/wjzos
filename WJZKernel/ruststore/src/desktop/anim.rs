//! anim.rs —— 应用启动 / 回到桌面缩放动画与启动完成后的应用切换。

use super::*;

/* ═══════════════════════════════════════════════════════════
 *  启动 / 回到桌面 缩放动画
 * ═══════════════════════════════════════════════════════════ */
pub(super) fn dock_tile_rect(g: &Geo, app: i32) -> (i32, i32, i32, i32) {
    let cx = g.dock_x + DOCK_PAD + SLOT / 2 + app * SLOT;
    let bottom = g.dock_y + g.dock_h - 9;
    (cx - TILE / 2, bottom - TILE, TILE, TILE)
}

/* 只恢复上一帧卡片的脏矩形，再画新卡片；背景快照由 C 层直接内存拷贝 */
pub(super) unsafe fn render_anim_frame(g: &Geo, d: &mut Desk, e: i32) {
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
pub(super) fn splash_rect(g: &Geo) -> (i32, i32, i32, i32) {
    let sw = if g.w >= 900 { 380 } else { g.w * 45 / 100 };
    let sh = if g.h >= 600 { 400 } else { g.h * 55 / 100 };
    ((g.w - sw) / 2, (g.h - sh) / 2 - 18, sw, sh)
}

/* 稳定最小桌面：停用启动缩放动画，改为立即切换，避免动画期间输入/合成状态错乱。 */
pub(super) unsafe fn start_launch_anim(g: &Geo, d: &mut Desk, app: i32,
                             _sx: i32, _sy: i32, _sw: i32, _sh: i32, _from_sw: bool) {
    d.sw_open = false;
    d.win = WIN_NONE;
    d.ctx_open = false;
    d.menu_open = -1;
    d.cc_open = false;
    d.anim = 0;
    d.anim_pw = 0;
    if app < 0 || app >= 5 { return; }
    d.running[app as usize] = true;
    d.proc_seq[app as usize] = 0;
    d.use_seq = d.use_seq.wrapping_add(1);
    d.used_tick[app as usize] = d.use_seq;
    d.fg = app;
    launch_proc(app);
    cur_hide();
    paint_app(g, d, app);
    cur_show();
}

/* 稳定最小桌面：停用回桌面缩放动画，立即恢复桌面（后台应用仍由控制中心管理）。 */
pub(super) unsafe fn start_home_anim(g: &Geo, d: &mut Desk) {
    d.anim = 0;
    d.anim_pw = 0;
    d.sw_open = false;
    d.cc_open = false;
    d.press_home = false;
    d.hover_dock = -1;
    d.hover_desk = -1;
    d.fg = APP_NONE;
    cur_hide();
    paint_all(g, d);
    wjz_ui_home_save();
    cur_show();
}

/* 启动完成后真正进入应用（GUI 应用为独立用户进程，桌面只负责合成/路由） */
pub(super) unsafe fn finish_launch(g: &Geo, d: &mut Desk, quit: &mut bool) {
    let app = d.anim_app;
    d.anim = 0;
    if app == APP_TERM {
        *quit = true;
        return;
    }
    if app < 0 || app >= 5 {
        d.fg = APP_NONE;
        cur_hide();
        paint_all(g, d);
        cur_show();
        return;
    }
    d.fg = app;
    launch_proc(app);
    cur_hide();
    paint_app(g, d, app);
    cur_show();
}
/* 按帧数推进（不依赖虚拟机里偏慢的单调时钟） */
pub(super) unsafe fn update_anim(g: &Geo, d: &mut Desk, quit: &mut bool) {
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
