//! switcher.rs —— 台前调度（iPadOS 风格多任务卡片视图）。

use super::*;

/* ═══════════════════════════════════════════════════════════
 *  台前调度（iPadOS 风格）：一个前台运行，后台挂起，卡片横向浏览
 * ═══════════════════════════════════════════════════════════ */
pub(super) fn ease_out(p: i32) -> i32 {
    if p <= 0 { return 0; }
    if p >= 1000 { return 1000; }
    let q = 1000 - p;
    1000 - (q * q / 1000 * q) / 1000
}

pub(super) unsafe fn sw_rebuild(d: &mut Desk) {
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

pub(super) fn sw_index_of(d: &Desk, app: i32) -> i32 {
    let mut i = 0i32;
    while i < NAPPS as i32 {
        if d.sw_order[i as usize] == app { return i; }
        i += 1;
    }
    0
}


pub(super) fn sw_card_rect(g: &Geo, d: &Desk, idx: i32) -> CardRect {
    let dx = idx - d.sw_sel;
    let ad = if dx < 0 { -dx } else { dx };
    let cw = if ad == 0 { 286 } else if ad == 1 { 238 } else { 218 };
    let ch = if ad == 0 { 388 } else if ad == 1 { 326 } else { 296 };
    let cx = g.w / 2 + dx * 272;
    /* 选中卡片拖动时跟随手指上移 */
    let mut dy = 0;
    if idx == d.sw_sel && d.sw_drag == idx { dy = -d.sw_dy; }
    CardRect { x: cx - cw / 2, y: (g.h - ch) / 2 - 14 + dy, w: cw, h: ch }
}

pub(super) unsafe fn sw_card_at(g: &Geo, d: &Desk, x: i32, y: i32) -> i32 {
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

pub(super) unsafe fn paint_stage_bg(g: &Geo) {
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

pub(super) unsafe fn draw_mini_rows(x: i32, y: i32, w: i32, n: i32, col: u32, gap: i32) {
    let mut i = 0i32;
    while i < n {
        blend_rrect(x, y + i * gap, w, 5, 2, col, 145);
        i += 1;
    }
}

/* 卡片里的应用缩略预览 */
pub(super) unsafe fn draw_preview(g: &Geo, app: i32, r: &CardRect, active: bool) {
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
pub(super) unsafe fn d_running_flag(app: i32) -> bool {
    if app >= 0 && (app as usize) < NAPPS { SW_VIEW_RUNNING[app as usize] } else { false }
}
pub(super) unsafe fn d_fg_val() -> i32 { SW_VIEW_FG }

pub(super) unsafe fn paint_switcher(g: &Geo, d: &Desk) {
    paint_stage_bg(g);
    wjz_ui_bg_save();          /* 干净的调度背景存档，之后只恢复背景+重画卡片 */
    paint_switcher_overlay(g, d);
}

pub(super) unsafe fn paint_switcher_overlay(g: &Geo, d: &Desk) {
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

/* 稳定最小桌面：台前调度入口已停用。所有触发点调用到此直接返回，
 * 不再绘制调度器，也不再改变 sw_open 状态。 */
pub(super) unsafe fn open_switcher(_g: &Geo, _d: &mut Desk) {
    /* 停用：由控制中心的「关闭当前/后台/全部软件」和 Dock 负责应用管理 */
}


pub(super) unsafe fn sw_repaint(g: &Geo, d: &Desk) {
    cur_hide();
    wjz_ui_bg_restore();
    paint_switcher_overlay(g, d);
    cur_show();
}

pub(super) unsafe fn sw_close_to(g: &Geo, d: &mut Desk, to_home: bool) {
    d.sw_open = false;
    d.sw_drag = -1;
    d.sw_dy = 0;
    d.sw_press = false;
    d.hover_dock = -1;
    d.hover_desk = -1;
    let prev = d.sw_prev;
    cur_hide();
    if !to_home && prev >= 0 && prev < 5 && d.running[prev as usize] {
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

pub(super) unsafe fn sw_close_card(g: &Geo, d: &mut Desk, idx: i32) {
    if idx < 0 || idx >= NAPPS as i32 { return; }
    let app = d.sw_order[idx as usize];
    if app >= 0 && (app as usize) < NAPPS {
        kill_app(app);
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

/* ── 台前调度 / 原生 app 输入分发 ─────────────────────────── */
pub(super) unsafe fn sw_key(g: &Geo, d: &mut Desk, ch: i32, quit: &mut bool) {
    let _ = quit;
    if ch == 27 { sw_close_to(g, d, false); return; }
    if ch == 9 { sw_close_to(g, d, false); return; }   /* Tab 再按一次关闭 */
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

pub(super) unsafe fn sw_mouse(g: &Geo, d: &mut Desk, x: i32, y: i32,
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
        d.sw_press = true;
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
        if !d.sw_press {
            /* 刚通过 Dock 图标 / 菜单 / 顶栏 ··· 按下打开调度器:
             * 这同一只手的松键事件不能当成"点空白返回桌面"。 */
            return;
        }
        d.sw_press = false;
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
