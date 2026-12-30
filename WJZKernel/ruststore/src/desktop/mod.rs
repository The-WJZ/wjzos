//! desktop/mod.rs —— WJZOS 桌面壳（只负责桌面合成、窗口/应用生命周期与输入路由）。
//!
//! 具体应用在 `crate::apps` 中各自独立成模块：
//!   · 文件 / 备忘录 / 计算器 —— 进程内原生应用（拥有各自的状态与绘制/输入方法）
//!   · 应用商店 —— apps/store.rs 的图形界面，通过 wjz_desk_launch(0) 以独立全屏循环运行
//!   · 设置 / 浏览器 —— 内核侧独立全屏应用（wjz_desk_launch / shell）
//!
//! 桌面壳子模块：
//!   · control_center.rs —— 控制中心（软件会话管理）
//!
//! 绘制全部落到共享 crate::ui 与 crate::ffi 上，本模块不直接碰 framebuffer。

use crate::apps::*;
use crate::ffi::*;
use crate::ui::*;

mod control_center;
use control_center::*;

/* ── 内核 GUI 合成服务 / 应用进程接口（gui.c） ─────────────── */
extern "C" {
    fn wjz_gui_service();
    fn wjz_gui_yield();
    fn wjz_gui_launch(app: i32, path: *const u8, arg: *const u8) -> i32;
    fn wjz_gui_launch_pkg(app: i32, id: *const u8, arg: *const u8) -> i32;
    fn wjz_gui_pkg_installed(id: *const u8) -> i32;
    fn wjz_gui_take_request() -> i32;
    fn wjz_gui_kill(app: i32) -> i32;
    fn wjz_gui_alive(app: i32) -> i32;
    fn wjz_gui_slot(app: i32) -> i32;
    fn wjz_gui_frame_seq(sid: i32) -> u32;
    fn wjz_gui_render(sid: i32);
    fn wjz_gui_send_mouse(app: i32, x: i32, y: i32, buttons: i32, prev: i32, wheel: i32);
    fn wjz_gui_send_key(app: i32, key: u32, ch: i32);
    fn wjz_gui_pending_note() -> i32;
    fn wjz_gui_focus_set(app: i32);
}

const PKG_FILES: &[u8] = "files\0".as_bytes();
const PKG_NOTES: &[u8] = "notes\0".as_bytes();
const PKG_CALC: &[u8] = "calc\0".as_bytes();


/* 虚拟键盘叠加层槽位（独立 ring-3 ELF；与监视器 6 不冲突，占 7） */
const PKG_KEYBOARD: &[u8] = "keyboard\0".as_bytes();
const APP_KBD: i32 = 7;
const KBD_PANEL_Y: i32 = 470;
/* 地球语言菜单弹在面板上方 (面板顶 - 96)，菜单点击也要转发给键盘槽位 */
const KBD_MENU_Y: i32 = 374;

pub(super) unsafe fn app_pkg_id(app: i32) -> *const u8 {
    match app {
        0 => PKG_FILES.as_ptr(),
        1 => PKG_NOTES.as_ptr(),
        2 => PKG_CALC.as_ptr(),
        _ => core::ptr::null(),
    }
}

/* 文件 / 备忘录 / 计算器从应用商店下载后才能运行；商店与设置是系统内置 */
pub(super) unsafe fn app_installed(app: i32) -> bool {
    match app {
        0 | 1 | 2 => wjz_gui_pkg_installed(app_pkg_id(app)) == 1,
        3 | 4 => true,
        _ => false,
    }
}

pub(super) unsafe fn launch_proc(app: i32) {
    if app >= 0 && app < 5 {
        if wjz_gui_alive(app) == 0 {
            match app {
                0 | 1 | 2 => {
                    wjz_gui_launch_pkg(app, app_pkg_id(app), core::ptr::null());
                }
                3 => { wjz_gui_launch(app, "/pkg/ui/store.elf\0".as_ptr(), core::ptr::null()); }
                4 => { wjz_gui_launch(app, "/pkg/ui/settings.elf\0".as_ptr(), core::ptr::null()); }
                _ => {}
            }
        }
    }
}

pub(super) unsafe fn kill_app(app: i32) {
    if app >= 0 && app < 5 {
        wjz_gui_kill(app);
    }
}

unsafe fn draw_proc_cc(g: &Geo) {
    let cr = appbar_cc_rect(g);
    rrect_grad(cr.x, cr.y, cr.w, cr.h, 9, 0x5E6FF0, 0x4450CC);
    let cw = txt_w(T_CC, 1);
    txt(cr.x + (cr.w - cw) / 2, cr.y + 6, T_CC, 1, WHITE);
}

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

const MENU0: [MItem; 12] = [
    MItem { label: "关于本机\0".as_bytes(), act: A_ABOUT },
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
const MENU1: [MItem; 7] = [
    MItem { label: "打开文件\0".as_bytes(), act: A_FILES },
    MItem { label: "新建备忘录\0".as_bytes(), act: A_NOTES },
    MItem { label: "打开计算器\0".as_bytes(), act: A_CALC },
    SEP,
    MItem { label: "打开应用商店\0".as_bytes(), act: A_STORE },
    MItem { label: "打开系统设置\0".as_bytes(), act: A_SETTINGS },
    MItem { label: "打开终端\0".as_bytes(), act: A_TERMINAL },
];
const MENU2: [MItem; 2] = [
    MItem { label: "重新绘制桌面\0".as_bytes(), act: A_REPAINT },
    MItem { label: "选回应用商店\0".as_bytes(), act: A_DEFAULT },
];
const MENU3: [MItem; 2] = [
    MItem { label: "键盘快捷键\0".as_bytes(), act: A_KEYS },
    MItem { label: "关于本机\0".as_bytes(), act: A_ABOUT },
];

/* 桌面右键菜单 */
const MENU_CTX: [MItem; 15] = [
    MItem { label: "打开文件\0".as_bytes(), act: A_FILES },
    MItem { label: "打开备忘录\0".as_bytes(), act: A_NOTES },
    MItem { label: "打开计算器\0".as_bytes(), act: A_CALC },
    SEP,
    MItem { label: "打开应用商店\0".as_bytes(), act: A_STORE },
    MItem { label: "打开系统设置\0".as_bytes(), act: A_SETTINGS },
    MItem { label: "打开终端\0".as_bytes(), act: A_TERMINAL },
    SEP,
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

const MI_H: i32 = 27;
const SEP_H: i32 = 9;
const DD_PAD: i32 = 6;

const WIN_NONE: i32 = 0;
const WIN_ABOUT: i32 = 1;
const WIN_KEYS: i32 = 2;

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
    proc_seq: [u32; 5],
    used_tick: [u32; NAPPS],
    use_seq: u32,
    sw_open: bool,
    sw_sel: i32,                /* 台前调度里选中的卡片序号 */
    sw_order: [i32; NAPPS],
    sw_prev: i32,
    sw_t0: i32,
    sw_drag: i32,               /* 正在上滑关闭的卡片序号, -1 无 */
    sw_dy: i32,
    sw_press: bool,             /* 本次左键按下发生在调度器内 (防止打开它的那一下松键立刻关掉) */
    /* ── 控制中心 ── */
    cc_open: bool,
    /* ── 虚拟键盘叠加层 ── */
    kbd_open: bool,
    kbd_seq: u32,
    /* ── 桌面图标拖拽 / 点击 ── */
    di_dx: [i32; NDI],
    di_dy: [i32; NDI],
    di_press: i32,
    di_px: i32,
    di_py: i32,
    di_gx: i32,
    di_gy: i32,
    di_moved: bool,
    dock_press: i32,
    dock_px: i32,
    dock_py: i32,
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
    /* ── 应用状态（各自独立模块，桌面只持有实例） ── */
}


mod wallpaper;
use wallpaper::*;
mod chrome;
use chrome::*;
mod switcher;
use switcher::*;
mod anim;
use anim::*;

unsafe fn paint_app(g: &Geo, d: &mut Desk, app: i32) {
    if app < 0 || app >= 5 { return; }
    let sid = wjz_gui_slot(app);
    if sid >= 0 {
        let seq = wjz_gui_frame_seq(sid);
        if seq != 0 {
            wjz_gui_render(sid);
            if app >= 3 { draw_proc_cc(g); }
            d.proc_seq[app as usize] = seq;
            return;
        }
    }
    fill(0, 0, g.w, g.h, 0xF2F3F7);
    let nm = APPS[app as usize].name;
    let nw = txt_w(nm, 3);
    txt((g.w - nw) / 2, g.h / 2 - 56, nm, 3, 0x1E293B);
    let st: &[u8] = if app < 3 && !app_installed(app) {
        "未安装 · 请打开应用商店下载\0".as_bytes()
    } else {
        "正在启动…\0".as_bytes()
    };
    let sw = txt_w(st, 1);
    txt((g.w - sw) / 2, g.h / 2 + 10, st, 1, if app < 3 && !app_installed(app) { 0xD97706 } else { 0x64748B });
    if app >= 3 { draw_proc_cc(g); }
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

/* 每轮主循环调用：回收退出进程、处理文件→备忘录请求、合成最新帧 */
unsafe fn pump_procs(g: &Geo, d: &mut Desk) {
    wjz_gui_service();
    /* 应用商店点「运行」：商店会退出，这里把已安装的应用拉到前台 */
    let req = wjz_gui_take_request();
    if req >= 0 && req <= 2 && app_installed(req) {
        d.anim = 0;
        d.fg = req;
        d.running[req as usize] = true;
        d.proc_seq[req as usize] = 0;
        launch_proc(req);
        if !d.cc_open && !d.sw_open {
            cur_hide();
            paint_app(g, d, req);
            cur_show();
        }
    }
    if wjz_gui_pending_note() != 0 {
        let nslot = wjz_gui_slot(APP_NOTES);
        if nslot >= 0 && wjz_gui_alive(APP_NOTES) != 0 {
            wjz_gui_send_key(APP_NOTES, 0, 20);
            if d.anim == 0 && d.fg != APP_NOTES && !d.cc_open && !d.sw_open {
                d.fg = APP_NOTES;
                d.running[APP_NOTES as usize] = true;
                cur_hide(); paint_app(g, d, APP_NOTES); cur_show();
            }
        } else if wjz_gui_alive(APP_NOTES) == 0 {
            d.running[APP_NOTES as usize] = true;
            d.proc_seq[APP_NOTES as usize] = 0;
            launch_proc(APP_NOTES);
            if d.anim == 0 && !d.cc_open && !d.sw_open {
                d.fg = APP_NOTES;
                cur_hide(); paint_app(g, d, APP_NOTES); cur_show();
            }
        }
    }
    let mut a = 0i32;
    while a < 5 {
        let ai = a as usize;
        if d.running[ai] && wjz_gui_alive(a) == 0 {
            let was_fg = d.fg == a;
            let installed = app_installed(a);
            d.running[ai] = false;
            d.used_tick[ai] = 0;
            d.proc_seq[ai] = 0;
            if was_fg {
                if !installed {
                    /* 没从应用商店下载：保留占位页提示去下载，不闪回桌面 */
                    d.fg = a;
                    if d.anim == 0 && !d.cc_open && !d.sw_open {
                        cur_hide(); paint_app(g, d, a); cur_show();
                    }
                } else {
                    d.fg = APP_NONE;
                    if d.anim == 0 && !d.cc_open && !d.sw_open {
                        cur_hide(); paint_all(g, d); wjz_ui_home_save(); cur_show();
                    }
                }
            }
            if d.sw_prev == a { d.sw_prev = APP_NONE; }
        }
        a += 1;
    }
    let mut fg_drawn = false;
    if d.anim == 0 && !d.cc_open && !d.sw_open && d.fg >= 0 && d.fg < 5 {
        let app = d.fg;
        let sid = wjz_gui_slot(app);
        if sid >= 0 {
            let seq = wjz_gui_frame_seq(sid);
            if seq != 0 && seq != d.proc_seq[app as usize] {
                cur_hide();
                wjz_gui_render(sid);
                if app >= 3 { draw_proc_cc(g); }
                cur_show();
                d.proc_seq[app as usize] = seq;
                fg_drawn = true;
            }
        }
    }

    /* ── 虚拟键盘叠加层：仅备忘录前台且已从商店安装时拉起，叠在备注帧之上 ── */
    if d.fg == APP_NOTES {
        if !d.kbd_open && wjz_gui_pkg_installed(PKG_KEYBOARD.as_ptr()) == 1 {
            wjz_gui_launch_pkg(APP_KBD, PKG_KEYBOARD.as_ptr(), core::ptr::null());
            d.kbd_open = true;
        }
    } else if d.kbd_open {
        wjz_gui_kill(APP_KBD);
        d.kbd_open = false;
        d.kbd_seq = 0;
    }
    if d.kbd_open {
        if wjz_gui_alive(APP_KBD) != 0 {
            let ks = wjz_gui_slot(APP_KBD);
            if ks >= 0 {
                let kseq = wjz_gui_frame_seq(ks);
                if kseq != 0 && (kseq != d.kbd_seq || fg_drawn) {
                    cur_hide();
                    wjz_gui_render(ks);
                    cur_show();
                    d.kbd_seq = kseq;
                }
            }
        } else {
            d.kbd_open = false;
            d.kbd_seq = 0;
        }
    }

    /* 登记当前焦点应用：键盘叠加层据此把文本投递给前台 */
    wjz_gui_focus_set(d.fg);
}

/* 启动应用：0..5 = APPS（文件/备忘录/计算器/商店/设置/终端）。
 * 稳定最小桌面：不做启动/回桌面缩放动画；未安装的商店应用直接带去应用商店。 */
unsafe fn launch_app(g: &Geo, d: &mut Desk, app: i32, from_mouse: bool, quit: &mut bool) {
    let _ = from_mouse;
    if app < 0 || app >= NAPPS as i32 { return; }
    if app == APP_TERM {
        d.win = WIN_NONE;
        d.ctx_open = false;
        d.menu_open = -1;
        d.cc_open = false;
        d.sw_open = false;
        *quit = true;
        return;
    }
    let mut target = app;
    if (target == APP_FILES || target == APP_NOTES || target == APP_CALC) && !app_installed(target) {
        target = APP_STORE;
    }
    let (sx, sy, sw, sh) = dock_tile_rect(g, target);
    start_launch_anim(g, d, target, sx, sy, sw, sh, false);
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
        A_STAGE => {}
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
    if ch == 9 {                     /* Tab: 台前调度已停用，保留选中循环 */ return; }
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
    let hdesk = if hbar < 0 { di_hit(g, d, x, y) } else { -1 };
    let hdock = if hbar < 0 && hdesk < 0 { dock_hit(g, x, y) } else { -1 };
    let released = !left && (prev_buttons & 1) != 0;

    /* 右键: 弹出桌面上下文菜单 */
    if rpressed {
        d.di_press = -1;
        d.dock_press = -1;
        if y >= g.mb {
            cur_hide();
            open_ctx(g, d, x, y);
            cur_show();
        }
        return;
    }

    /* 中键: 点图标/Dock 启动应用; 空白处切换选中应用 */
    if mpressed {
        d.di_press = -1;
        d.dock_press = -1;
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

    /* 滚轮: 在桌面循环切换选中的应用 */
    if wheel != 0 {
        d.di_press = -1;
        d.dock_press = -1;
        let step = if wheel > 0 { DOCK_SLOTS - 1 } else { 1 };
        cur_hide();
        set_sel(g, d, ((d.sel as i32 + step) % DOCK_SLOTS) as usize);
        cur_show();
        return;
    }

    /* 左键按下: 菜单栏立即展开; 桌面图标 / Dock 图标先记录按下位置,
     * 松开时区分「点击(启动)」和「拖动」两种手势。 */
    if pressed {
        d.di_press = -1;
        d.dock_press = -1;
        if hbar >= 0 {
            cur_hide();
            open_menu(g, d, hbar);
            cur_show();
        } else if hdesk >= 0 {
            d.sel = hdesk as usize;
            let (tx, ty) = di_pos(g, d, hdesk);
            d.di_press = hdesk;
            d.di_px = x;
            d.di_py = y;
            d.di_gx = x - tx;
            d.di_gy = y - ty;
            d.di_moved = false;
            d.hover_desk = -1;
            d.hover_dock = -1;
            cur_hide();
            repaint_di(g, d, hdesk);
            cur_show();
        } else if hdock >= 0 {
            d.sel = hdock as usize;
            d.dock_press = hdock;
            d.dock_px = x;
            d.dock_py = y;
            cur_hide();
            repaint_dock(g, d);
            cur_show();
        }
        return;
    }

    /* 按住左键移动桌面图标: 超过阈值进入拖动模式，图标跟随指针。 */
    if left && d.di_press >= 0 {
        let dxm = x - d.di_px;
        let dym = y - d.di_py;
        if dxm > 8 || dxm < -8 || dym > 8 || dym < -8 {
            d.di_moved = true;
        }
        if d.di_moved {
            let idx = d.di_press;
            let (ox, oy) = di_pos(g, d, idx);
            let (bx, by) = di_base_pos(g, idx);
            let mut tx = x - d.di_gx;
            let mut ty = y - d.di_gy;
            let max_x = g.w - DI_TILE - 8;
            let max_y = g.dock_y - DI_TILE - 34;
            if tx < 8 { tx = 8; }
            if tx > max_x { tx = max_x; }
            if ty < g.mb + 8 { ty = g.mb + 8; }
            if ty > max_y { ty = max_y; }
            let ndx = tx - bx;
            let ndy = ty - by;
            if ndx != d.di_dx[idx as usize] || ndy != d.di_dy[idx as usize] {
                cur_hide();
                d.di_dx[idx as usize] = ndx;
                d.di_dy[idx as usize] = ndy;
                /* 先更新坐标再补旧新两块区域: 旧位置不会残留拖动前的影子 */
                restore_region(g, d, ox - 16, oy - 14, DI_TILE + 32, DI_TILE + 64);
                restore_region(g, d, tx - 16, ty - 14, DI_TILE + 32, DI_TILE + 64);
                cur_show();
            }
        }
        return;
    }

    /* Dock 图标按住后拖开太远: 取消本次点击 */
    if left && d.dock_press >= 0 {
        let dxm = x - d.dock_px;
        let dym = y - d.dock_py;
        if dxm > 14 || dxm < -14 || dym > 14 || dym < -14 {
            d.dock_press = -1;
        }
        return;
    }

    /* 松开左键: 未移动 -> 点击启动; 已移动 -> 结束拖动并记住布局 */
    if released {
        if d.di_press >= 0 {
            let idx = d.di_press;
            let moved = d.di_moved;
            d.di_press = -1;
            d.di_moved = false;
            if moved {
                cur_hide();
                let (tx, ty) = di_pos(g, d, idx);
                restore_region(g, d, tx - 16, ty - 14, DI_TILE + 32, DI_TILE + 64);
                d.hover_desk = -1;
                wjz_ui_home_save();
                cur_show();
            } else {
                d.sel = idx as usize;
                launch_app(g, d, idx, true, quit);
            }
            return;
        }
        if d.dock_press >= 0 {
            let slot = d.dock_press;
            d.dock_press = -1;
            if dock_hit(g, x, y) == slot {
                d.sel = slot as usize;
                launch_app(g, d, slot, true, quit);
            } else {
                cur_hide();
                repaint_dock(g, d);
                cur_show();
            }
            return;
        }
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

unsafe fn app_mouse(g: &Geo, d: &mut Desk, x: i32, y: i32,
                    buttons: i32, prev: i32, wheel: i32, quit: &mut bool) {
    let _ = quit;
    let app = d.fg;
    if app < 0 || app >= 5 { return; }
    let left = (buttons & 1) != 0;
    let pressed = left && (prev & 1) == 0;
    let released = !left && (prev & 1) != 0;
    let rpressed = (buttons & 2) != 0 && (prev & 2) == 0;
    let _ = rpressed;  /* 台前调度已停用：应用内右键不再打开调度器 */

    /* 底部 Home 指示条：点一下或上滑都直接回桌面 */
    if pressed && y >= g.h - 30 {
        d.press_home = true;
        d.press_y0 = y;
        d.press_x0 = x;
        return;
    }
    if left && d.press_home { return; }
    if released && d.press_home {
        d.press_home = false;
        start_home_anim(g, d);
        return;
    }

    /* 键盘叠加层区域（含上方弹出的语言菜单）：点按/移动直接转发给键盘槽位，不落到前台应用 */
    if d.kbd_open && y >= KBD_MENU_Y {
        wjz_gui_send_mouse(APP_KBD, x, y, buttons, prev, wheel);
        return;
    }

    /* 文件 / 备忘录 / 计算器：顶栏由桌面壳绘制，按钮由桌面壳处理 */
    if app < 3 && pressed && y < APPBAR_H {
        if x < 98 { start_home_anim(g, d); return; }
        if x > g.w / 2 - 42 && x < g.w / 2 + 42 { return; }
        if in_rect(&appbar_cc_rect(g), x, y) { open_cc(g, d); return; }
        if app == APP_NOTES && in_rect(&appbar_save_rect(g), x, y) {
            wjz_gui_send_key(APP_NOTES, 0, 19);   /* 通知备忘录进程保存 */
            return;
        }
        return;
    }
    if app < 3 && y < APPBAR_H && buttons == 0 && prev == 0 { return; }

    /* 商店 / 设置：自带顶栏，桌面只额外叠一个控制中心胶囊按钮 */
    if app >= 3 && pressed && in_rect(&appbar_cc_rect(g), x, y) {
        open_cc(g, d);
        return;
    }

    if buttons != 0 || prev != 0 || wheel != 0 || pressed || released {
        wjz_gui_send_mouse(app, x, y, buttons, prev, wheel);
    }
}

unsafe fn app_key(g: &Geo, d: &mut Desk, ch: i32) {
    let app = d.fg;
    if app < 0 || app >= 5 { return; }
    if ch == 27 { start_home_anim(g, d); return; }
    if ch == 9 { return; }  /* 台前调度已停用 */
    if ch == 19 && app == APP_NOTES { wjz_gui_send_key(APP_NOTES, 0, 19); return; }
    if ch != 0 { wjz_gui_send_key(app, 0, ch); }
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
        proc_seq: [0; 5],
        used_tick: [0; NAPPS],
        use_seq: 0,
        sw_open: false,
        sw_sel: 0,
        sw_order: [0, 1, 2, 3, 4, 5],
        sw_prev: APP_NONE,
        sw_t0: 0,
        sw_drag: -1,
        sw_dy: 0,
        sw_press: false,
        cc_open: false,
        kbd_open: false,
        kbd_seq: 0,
        di_dx: [0; NDI],
        di_dy: [0; NDI],
        di_press: -1,
        di_px: 0,
        di_py: 0,
        di_gx: 0,
        di_gy: 0,
        di_moved: false,
        dock_press: -1,
        dock_px: 0,
        dock_py: 0,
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
        let timeout = if d.anim != 0 { 4 } else if d.fg >= 0 && d.fg < 5 && !d.cc_open && !d.sw_open { 16 } else { 110 };
        let rc = wjz_ui_poll(timeout, &mut t, &mut key, &mut ch, &mut x, &mut y,
                             &mut buttons, &mut wheel);
        let _ = key;
        if rc == 0 && d.anim == 0 {
            if t == 0 {
                if d.cc_open {
                    cc_key(&g, &mut d, ch);
                } else if d.sw_open {
                    sw_key(&g, &mut d, ch, &mut quit);
                } else if d.fg >= 0 && d.fg < 5 {
                    app_key(&g, &mut d, ch);
                } else {
                    handle_key(&g, &mut d, ch, &mut quit);
                }
            } else {
                d.last_mx = x;
                d.last_my = y;
                if d.cc_open {
                    cc_mouse(&g, &mut d, x, y, buttons, prev_buttons);
                } else if d.sw_open {
                    sw_mouse(&g, &mut d, x, y, buttons, prev_buttons, wheel, &mut quit);
                } else if d.fg >= 0 && d.fg < 5 {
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
        pump_procs(&g, &mut d);
        wjz_gui_yield();

        /* 分钟变了: 只在桌面空闲时刷新菜单栏时钟 */
        let ck = read_clock();
        let mid = minute_id(&ck);
        if mid != last_min {
            last_min = mid;
            if d.anim == 0 && !d.sw_open && !d.cc_open && d.fg == APP_NONE &&
               d.win == WIN_NONE && d.menu_open < 0 && !d.ctx_open {
                cur_hide();
                paint_menubar(&g, &d, &ck);
                cur_show();
            }
        }
    }

    wjz_ui_leave();
}
