//! store.rs —— 应用商店的图形界面（独立应用模块，no_std，不分配）。
//!
//! 只做三件事: 把清单画成能点、能键控的列表; 调 store 核心层的安装接口;
//! 用弹窗把结果告诉用户。绘制全部落到共享 ui / ffi 上,
//! 这里不认识 framebuffer / vfs，也不依赖桌面内部状态。
//!
//! 注意: Rust 的 b"..." 只接受 ASCII, 中文文本统一放在下面的 ZS* 常量里。

use core::cmp::min;
use crate::ffi::*;

/* 配色跟设置页的浅色主题一致 */
const BASE: u32 = 0xF3F3F3;
const CARD: u32 = 0xFFFFFF;
const PANE: u32 = 0xEDEDF2;
const STROKE: u32 = 0xE2E2E8;
const TEXT: u32 = 0x1A1A1A;
const SUB: u32 = 0x66666C;
const ACCENT: u32 = 0x0078D4;
const WHITE: u32 = 0xFFFFFF;
const SHADOW: u32 = 0xC8C8CE;

const ICON_COLORS: [u32; 4] = [0x0078D4, 0x00A67E, 0x8A4FD8, 0xD97706];

const MAX_ROWS: usize = 24;
const K_UP: u32 = 0x81;
const K_DOWN: u32 = 0x82;
const K_HOME: u32 = 0x87;
const K_END: u32 = 0x88;

/* ── 文案（NUL 结尾，直接喂 C） ───────────────────────────── */
const ZS_TITLE: &[u8] = "应用商店\0".as_bytes();
const ZS_ALL: &[u8] = "全部\0".as_bytes();
const ZS_INST: &[u8] = "已安装\0".as_bytes();
const ZS_SRC_REMOTE: &[u8] = "清单: 服务器\0".as_bytes();
const ZS_SRC_LOCAL: &[u8] = "清单: 离线\0".as_bytes();
const ZS_EMPTY1: &[u8] = "还没装任何应用\0".as_bytes();
const ZS_EMPTY0: &[u8] = "连不上服务器，按 R 重试\0".as_bytes();
const ZS_HINT: &[u8] = "↑↓ 选择   Enter 安装/运行   Tab 切页   滚轮滚动   右键返回   R 刷新   Esc 退出\0".as_bytes();
const ZS_INSTALL: &[u8] = "安装\0".as_bytes();
const ZS_RUN: &[u8] = "运行\0".as_bytes();
const ZS_OK: &[u8] = "好的\0".as_bytes();
const ZS_WAIT: &[u8] = "正在从服务器取包，请稍等…\0".as_bytes();
const ZS_INSTALLING: &[u8] = "正在安装 \0".as_bytes();
const ZS_DONE: &[u8] = "安装完成\0".as_bytes();
const ZS_WROTE: &[u8] = "已写入 \0".as_bytes();
const ZS_DISK_OK: &[u8] = "写盘后逐字节校验通过，重启还在。\0".as_bytes();
const ZS_RAM_OK: &[u8] = "没挂 ext2，装进了内存盘，重启会丢。\0".as_bytes();
const ZS_RUN_END: &[u8] = "运行结束\0".as_bytes();
const ZS_RUN_END2: &[u8] = "进程已退出，界面已恢复。\0".as_bytes();
/* 空行：不能直接用 b"" —— 零长切片在链接脚本里可能落到地址 0，
 * Rust 会把它当成空指针而 ud2。用只含一个 NUL 的常量最稳。 */
const ZS_NONE: &[u8] = "\0".as_bytes();
const ZS_LOADING: &[u8] = "正在取清单\0".as_bytes();

#[derive(Clone, Copy)]
struct Row {
    id: [u8; 24],
    name: [u8; 48],
    ver: [u8; 12],
    size: [u8; 16],
    desc: [u8; 80],
    inst: bool,
}

impl Row {
    const EMPTY: Row = Row {
        id: [0; 24], name: [0; 48], ver: [0; 12],
        size: [0; 16], desc: [0; 80], inst: false,
    };
}

static mut ROWS: [Row; MAX_ROWS] = [Row::EMPTY; MAX_ROWS];
static mut NROWS: usize = 0;
static mut VIEW: [usize; MAX_ROWS] = [0; MAX_ROWS];
static mut NVIEW: usize = 0;
static mut SEL: usize = 0;
static mut OFF: usize = 0;
static mut TAB: i32 = 0;          /* 0 = 全部, 1 = 已安装 */
static mut REMOTE: bool = false;
static mut EXIT: bool = false;

/* ── 字符串小工具 ─────────────────────────────────────────── */
fn put(dst: &mut [u8], s: &[u8]) {
    if dst.is_empty() { return; }
    let n = min(s.len(), dst.len() - 1);
    dst[..n].copy_from_slice(&s[..n]);
    dst[n] = 0;
}

fn end_of(dst: &[u8]) -> usize {
    let mut n = 0;
    while n < dst.len() && dst[n] != 0 { n += 1; }
    n
}

fn push(dst: &mut [u8], s: &[u8]) {
    let n = end_of(dst);
    if n + 1 >= dst.len() { return; }
    let k = min(s.len(), dst.len() - 1 - n);
    dst[n..n + k].copy_from_slice(&s[..k]);
    dst[n + k] = 0;
}

fn dec_str(v: usize) -> [u8; 12] {
    let mut out = [0u8; 12];
    let mut tmp = [0u8; 8];
    let mut k = 0;
    let mut v = v;
    if v == 0 { out[0] = b'0'; out[1] = 0; return out; }
    while v > 0 && k < 8 { tmp[k] = b'0' + (v % 10) as u8; v /= 10; k += 1; }
    for i in 0..k { out[i] = tmp[k - 1 - i]; }
    out[k] = 0;
    out
}

/// /mnt/apps/<id>.elf 或 /tmp/<id>.elf
fn path_of(id: &[u8], out: &mut [u8]) {
    put(out, crate::dest());
    push(out, b"/");
    push(out, id);
    push(out, b".elf");
}

/* ── 清单 ─────────────────────────────────────────────────── */
fn fill_rows(buf: &[u8]) {
    unsafe {
        NROWS = 0;
        let mut start = 0usize;
        let mut i = 0usize;
        while i <= buf.len() && NROWS < MAX_ROWS {
            if i == buf.len() || buf[i] == b'\n' || buf[i] == b'\r' {
                if i > start {
                    let line = &buf[start..i];
                    let mut parts: [&[u8]; 5] = [&[]; 5];
                    crate::split5(line, &mut parts);
                    let id = crate::field(&parts, 0);
                    if !id.is_empty() {
                        let mut r = Row::EMPTY;
                        put(&mut r.id, id);
                        put(&mut r.name, crate::field(&parts, 1));
                        put(&mut r.ver, crate::field(&parts, 2));
                        put(&mut r.size, crate::field(&parts, 3));
                        put(&mut r.desc, crate::field(&parts, 4));
                        let mut p = [0u8; 96];
                        path_of(id, &mut p);
                        r.inst = wjz_path_exists(p.as_ptr()) == 1;
                        ROWS[NROWS] = r;
                        NROWS += 1;
                    }
                }
                start = i + 1;
            }
            i += 1;
        }
    }
}

unsafe fn load_rows(force_remote: bool) {
    if force_remote || crate::INDEX_LEN == 0 {
        if force_remote {
            crate::INDEX_LEN = 0;
            crate::INDEX_REMOTE = 0;
        }
        REMOTE = false;
        if wjz_net_ready() == 1 && crate::fetch_index() == 0 {
            REMOTE = true;
        } else {
            /* 商店只列服务器上的包：连不上服务器就显示空清单，不拿本地包充数 */
            crate::INDEX_LEN = 0;
        }
    }
    let buf = crate::index_bytes();
    fill_rows(buf);
    build_view();
}

unsafe fn build_view() {
    NVIEW = 0;
    for i in 0..NROWS {
        if TAB == 1 && !ROWS[i].inst { continue; }
        VIEW[NVIEW] = i;
        NVIEW += 1;
    }
    if NVIEW == 0 { SEL = 0; OFF = 0; return; }
    if SEL >= NVIEW { SEL = NVIEW - 1; }
    if OFF > SEL { OFF = SEL; }
}

fn installed_count() -> usize {
    let mut n = 0;
    unsafe { for i in 0..NROWS { if ROWS[i].inst { n += 1 } } }
    n
}

/* ── 布局 ─────────────────────────────────────────────────── */
struct Lay { w: i32, h: i32, x: i32, cw: i32, y0: i32, bottom: i32, rh: i32 }

fn layout() -> Lay {
    let mut w = 1024i32;
    let mut h = 768i32;
    unsafe { wjz_ui_size(&mut w, &mut h) };
    if w <= 0 || h <= 0 { w = 1024; h = 768; }
    let x = 24;
    Lay { w, h, x, cw: w - 48, y0: 124, bottom: h - 48, rh: 76 }
}

fn per_page(l: &Lay) -> usize {
    (((l.bottom - l.y0) / l.rh).max(1)) as usize
}

/* ── 绘制 ─────────────────────────────────────────────────── */
unsafe fn draw() {
    let l = layout();
    let (w, h) = (l.w, l.h);

    /* 整屏重画前先把指针收起来: 它存的底图马上被盖掉, 不先收起来,
     * 下一次移动指针时会把旧像素(桌面上的蓝色图标)糊回新画面。 */
    wjz_ui_cursor(0, 0, 0);

    wjz_ui_fill(0, 0, w, h, BASE);
    wjz_ui_fill(0, 0, w, 72, CARD);
    wjz_ui_fill(0, 71, w, 1, STROKE);
    wjz_ui_text(28, 24, ZS_TITLE.as_ptr(), 2, TEXT, CARD);

    let src: &[u8] = if REMOTE { ZS_SRC_REMOTE } else { ZS_SRC_LOCAL };
    let sw = wjz_ui_text_w(src.as_ptr(), 1);
    /* 右上角留给桌面壳叠加的「控制中心」胶囊，清单来源文字往左挪，避免重叠 */
    wjz_ui_text(w - 200 - sw, 28, src.as_ptr(), 1, SUB, CARD);
    /* 关闭 ×: 字体里没有合适的符号, 用两笔粗线凑 */
    wjz_ui_fill(w - 40, 30, 12, 2, SUB);
    wjz_ui_fill(w - 40, 36, 12, 2, SUB);

    let mut tx = 28;
    for (label, id) in [(ZS_ALL, 0i32), (ZS_INST, 1i32)] {
        let tw = wjz_ui_text_w(label.as_ptr(), 1) + 32;
        let on = TAB == id;
        wjz_ui_fill(tx, 86, tw, 28, if on { ACCENT } else { CARD });
        if !on {
            wjz_ui_fill(tx, 86, tw, 1, STROKE);
            wjz_ui_fill(tx, 113, tw, 1, STROKE);
        }
        wjz_ui_text(tx + 16, 92, label.as_ptr(), 1,
                    if on { WHITE } else { SUB },
                    if on { ACCENT } else { CARD });
        tx += tw + 10;
    }

    let per = per_page(&l);
    let mut drawn = 0usize;
    for k in OFF..NVIEW {
        if drawn >= per { break; }
        let y = l.y0 + drawn as i32 * l.rh;
        draw_row(&l, VIEW[k], k == SEL, y);
        drawn += 1;
    }

    if NVIEW == 0 {
        let msg: &[u8] = if TAB == 1 { ZS_EMPTY1 } else { ZS_EMPTY0 };
        let mw = wjz_ui_text_w(msg.as_ptr(), 1);
        wjz_ui_text((w - mw) / 2, (l.y0 + l.bottom) / 2, msg.as_ptr(), 1, SUB, BASE);
    }

    wjz_ui_fill(0, h - 44, w, 44, CARD);
    wjz_ui_fill(0, h - 44, w, 1, STROKE);
    wjz_ui_text(28, h - 28, ZS_HINT.as_ptr(), 1, SUB, CARD);

    let mut tail = [0u8; 96];
    put(&mut tail, "共 \0".as_bytes());
    let n1 = dec_str(NROWS);
    push(&mut tail, &n1);
    push(&mut tail, " 个   已装 \0".as_bytes());
    let n2 = dec_str(installed_count());
    push(&mut tail, &n2);
    let tw = wjz_ui_text_w(tail.as_ptr(), 1);
    wjz_ui_text(w - 28 - tw, h - 28, tail.as_ptr(), 1, SUB, CARD);

    /* 画完了再把指针按新底图放回来 (mode 1 = 重采背景, 不贴旧像素) */
    wjz_ui_cursor(1, 0, 0);
}

unsafe fn text_clip(x: i32, y: i32, s: *const u8, scale: i32, fg: u32, bg: u32, maxw: i32) {
    let full = wjz_ui_text_w(s, scale);
    if full <= maxw { wjz_ui_text(x, y, s, scale, fg, bg); return; }

    let mut buf = [0u8; 96];
    let mut wpx = 0i32;
    let mut i = 0usize;
    while i < 95 {
        let c = *s.add(i);
        if c == 0 { break; }
        let adv = if c < 0x80 { 8 } else { 16 } * scale;
        if wpx + adv > maxw - 8 * scale { break; }
        buf[i] = c;
        wpx += adv;
        i += 1;
    }
    buf[i] = 0;
    if i > 0 { wjz_ui_text(x, y, buf.as_ptr(), scale, fg, bg); }
    wjz_ui_text(x + wpx, y, b"...\0".as_ptr(), scale, fg, bg);
}

unsafe fn draw_row(l: &Lay, i: usize, sel: bool, y: i32) {
    let r = ROWS[i];
    let card = CARD;
    let rh = l.rh - 6;

    wjz_ui_fill(l.x, y, l.cw, rh, card);
    let line = if sel { ACCENT } else { STROKE };
    wjz_ui_fill(l.x, y, l.cw, 1, line);
    wjz_ui_fill(l.x, y + rh - 1, l.cw, 1, line);
    wjz_ui_fill(l.x, y, 1, rh, line);
    wjz_ui_fill(l.x + l.cw - 1, y, 1, rh, line);
    if sel { wjz_ui_fill(l.x, y, 5, rh, ACCENT); }

    let icon = ICON_COLORS[i % ICON_COLORS.len()];
    wjz_ui_fill(l.x + 18, y + 14, 40, 40, icon);
    let mut letter = [0u8; 2];
    let c = r.id[0];
    letter[0] = if c >= b'a' && c <= b'z' { c - 32 } else { c };
    wjz_ui_text(l.x + 30, y + 26, letter.as_ptr(), 2, WHITE, icon);

    wjz_ui_text(l.x + 72, y + 12, r.name.as_ptr(), 1, TEXT, card);
    text_clip(l.x + 72, y + 36, r.desc.as_ptr(), 1, SUB, card, l.cw - 72 - 190);

    let mut meta = [0u8; 44];
    put(&mut meta, b"v");
    push(&mut meta, &r.ver);
    push(&mut meta, b"  \xc2\xb7  ");
    push(&mut meta, &r.size);
    let mw = wjz_ui_text_w(meta.as_ptr(), 1);
    wjz_ui_text(l.x + l.cw - 16 - mw, y + 12, meta.as_ptr(), 1, SUB, card);

    let bw = 96;
    let bh = 30;
    let bx = l.x + l.cw - 16 - bw;
    let by = y + 32;
    if r.inst {
        wjz_ui_fill(bx, by, bw, bh, card);
        wjz_ui_fill(bx, by, bw, 1, ACCENT);
        wjz_ui_fill(bx, by + bh - 1, bw, 1, ACCENT);
        wjz_ui_fill(bx, by, 1, bh, ACCENT);
        wjz_ui_fill(bx + bw - 1, by, 1, bh, ACCENT);
        let tw = wjz_ui_text_w(ZS_RUN.as_ptr(), 1);
        wjz_ui_text(bx + (bw - tw) / 2, by + 7, ZS_RUN.as_ptr(), 1, ACCENT, card);
    } else {
        wjz_ui_fill(bx, by, bw, bh, ACCENT);
        let tw = wjz_ui_text_w(ZS_INSTALL.as_ptr(), 1);
        wjz_ui_text(bx + (bw - tw) / 2, by + 7, ZS_INSTALL.as_ptr(), 1, WHITE, ACCENT);
    }
}

/* ── 弹窗 ─────────────────────────────────────────────────── */
unsafe fn dialog(title: &[u8], line1: &[u8], line2: &[u8]) {
    let l = layout();
    let dw = min(460, l.w - 80);
    let dh = 190;
    let dx = (l.w - dw) / 2;
    let dy = (l.h - dh) / 2;

    wjz_ui_cursor(0, 0, 0);          /* 弹窗会盖住指针脚下, 先收起来 */
    wjz_ui_fill(dx + 4, dy + 4, dw, dh, SHADOW);
    wjz_ui_fill(dx, dy, dw, dh, CARD);
    wjz_ui_fill(dx, dy, dw, 1, STROKE);
    wjz_ui_fill(dx, dy + dh - 1, dw, 1, STROKE);
    wjz_ui_fill(dx, dy, 1, dh, STROKE);
    wjz_ui_fill(dx + dw - 1, dy, 1, dh, STROKE);

    wjz_ui_text(dx + 24, dy + 18, title.as_ptr(), 2, TEXT, CARD);
    wjz_ui_text(dx + 24, dy + 62, line1.as_ptr(), 1, SUB, CARD);
    if line2[0] != 0 { wjz_ui_text(dx + 24, dy + 86, line2.as_ptr(), 1, SUB, CARD); }

    let bw = 96;
    let bh = 32;
    let bx = dx + dw - 24 - bw;
    let by = dy + dh - 24 - bh;
    wjz_ui_fill(bx, by, bw, bh, ACCENT);
    let tw = wjz_ui_text_w(ZS_OK.as_ptr(), 1);
    wjz_ui_text(bx + (bw - tw) / 2, by + 8, ZS_OK.as_ptr(), 1, WHITE, ACCENT);
    wjz_ui_cursor(1, 0, 0);

    loop {
        let (mut ty, mut key, mut ch, mut x, mut y, mut buttons, mut wheel) =
            (0i32, 0u32, 0i32, 0i32, 0i32, 0i32, 0i32);
        if wjz_ui_read(&mut ty, &mut key, &mut ch, &mut x, &mut y,
                       &mut buttons, &mut wheel) != 0 { continue; }
        if ty == 0 {
            if ch >= K_UP as i32 && ch <= K_END as i32 { continue; }
            if ch == 27 || ch == 3 { return; }
            if ch == b'\n' as i32 || ch == b'\r' as i32 || ch == b' ' as i32 { return; }
        } else {
            if (buttons & 1) != 0 {
                if x >= bx && x < bx + bw && y >= by && y < by + bh { return; }
            } else if (buttons & 2) != 0 {
                return;      /* 右键 = 关闭弹窗 (同 Esc) */
            }
        }
    }
}

unsafe fn progress(title: &[u8]) {
    let l = layout();
    let dw = min(420, l.w - 80);
    let dh = 150;
    let dx = (l.w - dw) / 2;
    let dy = (l.h - dh) / 2;
    wjz_ui_cursor(0, 0, 0);
    wjz_ui_fill(dx + 4, dy + 4, dw, dh, SHADOW);
    wjz_ui_fill(dx, dy, dw, dh, CARD);
    wjz_ui_fill(dx, dy, dw, 1, STROKE);
    wjz_ui_fill(dx, dy + dh - 1, dw, 1, STROKE);
    wjz_ui_fill(dx, dy, 1, dh, STROKE);
    wjz_ui_fill(dx + dw - 1, dy, 1, dh, STROKE);
    wjz_ui_text(dx + 24, dy + 20, title.as_ptr(), 2, TEXT, CARD);
    wjz_ui_text(dx + 24, dy + 66, ZS_WAIT.as_ptr(), 1, SUB, CARD);
    wjz_ui_fill(dx + 24, dy + 104, dw - 48, 8, PANE);
    wjz_ui_fill(dx + 24, dy + 104, (dw - 48) / 3, 8, ACCENT);
    wjz_ui_cursor(1, 0, 0);
}

/* ── 动作 ─────────────────────────────────────────────────── */
unsafe fn do_install(k: usize) {
    if k >= NVIEW { return; }
    let i = VIEW[k];
    let id = ROWS[i].id;
    let name = ROWS[i].name;

    /* 必须联网从应用商店服务器下载，镜像里不再携带这些应用 */
    let mut title = [0u8; 96];
    put(&mut title, ZS_INSTALLING);
    push(&mut title, &name);
    progress(&title);

    let rc = crate::install_pkg(&id);
    match rc {
        0 => {
            ROWS[i].inst = true;
            build_view();
            draw();                      /* 先把列表刷成「运行」，弹窗压在干净底上 */
            let mut l1 = [0u8; 96];
            put(&mut l1, ZS_WROTE);
            push(&mut l1, crate::dest());
            push(&mut l1, b"/");
            push(&mut l1, &id);
            push(&mut l1, b".elf");
            let l2: &[u8] = if crate::on_disk() { ZS_DISK_OK } else { ZS_RAM_OK };
            dialog(ZS_DONE, &l1, l2);
        }
        -1 => dialog("装不了\0".as_bytes(), "网络没就绪，先 net dhcp。\0".as_bytes(), ZS_NONE),
        -2 => dialog("下载失败\0".as_bytes(),
                     "服务器没给这个包，或 HTTP 出错。\0".as_bytes(), ZS_NONE),
        -5 => dialog("下载失败\0".as_bytes(),
                     "必须连接应用商店服务器才能下载安装。\0".as_bytes(), ZS_NONE),
        -3 => dialog("文件不对\0".as_bytes(),
                     "下回来的不是 ELF，没写盘。\0".as_bytes(), ZS_NONE),
        _  => dialog("写盘失败\0".as_bytes(),
                     "ext2 盘可能只读，或者空间不够。\0".as_bytes(), ZS_NONE),
    }
}

fn eq_id(id: &[u8], name: &[u8]) -> bool {
    let n = end_of(id);
    n == name.len() && &id[..n] == name
}

unsafe fn do_run(k: usize) {
    if k >= NVIEW { return; }
    let i = VIEW[k];
    if !ROWS[i].inst { return; }
    let id = ROWS[i].id;
    /* 文件 / 备忘录 / 计算器是桌面 GUI 应用：通知桌面壳在商店退出后切到它 */
    let app = if eq_id(&id, b"files") { 0 }
              else if eq_id(&id, b"notes") { 1 }
              else if eq_id(&id, b"calc") { 2 }
              else { -1 };
    if app >= 0 {
        wjz_user_gui_request(app);
        EXIT = true;
        return;
    }
    if eq_id(&id, b"browser") {
        dialog("浏览器已安装\0".as_bytes(),
               "回到终端运行 browser 命令启动。\0".as_bytes(), ZS_NONE);
        return;
    }
    if eq_id(&id, b"monitor") {
        /* 系统监视器: 已下载到本地的独立 GUI 包, 内核 syscall 49 拉起,
         * 内核 standalone 事件循环跑到它退出后返回, 再重画商店列表。 */
        wjz_gui_run_pkg(6, id.as_ptr());
        draw();
        dialog(ZS_RUN_END, ZS_RUN_END2, ZS_NONE);
        return;
    }
    let mut p = [0u8; 96];
    path_of(&ROWS[i].id, &mut p);
    wjz_ui_cursor(0, 0, 0);
    let _rc = wjz_run_file(p.as_ptr());
    /* 用户程序会往控制台打字，回来整屏重画就干净了 */
    draw();
    dialog(ZS_RUN_END, ZS_RUN_END2, ZS_NONE);
}

unsafe fn activate(k: usize) {
    if k >= NVIEW { return; }
    let i = VIEW[k];
    if ROWS[i].inst { do_run(k) } else { do_install(k) }
}

unsafe fn click(x: i32, y: i32) {
    let l = layout();

    if y < 72 && x > l.w - 60 { EXIT = true; return; }

    let mut tx = 28;
    for (label, id) in [(ZS_ALL, 0i32), (ZS_INST, 1i32)] {
        let tw = wjz_ui_text_w(label.as_ptr(), 1) + 32;
        if y >= 86 && y < 114 && x >= tx && x < tx + tw {
            TAB = id;
            SEL = 0;
            OFF = 0;
            build_view();
            return;
        }
        tx += tw + 10;
    }

    if y < l.y0 || y >= l.bottom { return; }
    let row = ((y - l.y0) / l.rh) as usize;
    if row >= per_page(&l) { return; }
    let k = OFF + row;
    if k >= NVIEW { return; }

    let bw = 96;
    let bx = l.x + l.cw - 16 - bw;
    SEL = k;
    if x >= bx && x < bx + bw { activate(k); }
}

/* ── 入口 ─────────────────────────────────────────────────── */
pub(crate) unsafe fn run() {
    wjz_ui_enter();
    /* 先画一张「正在取清单」的卡：连不上的时候内核 HTTP 要等很久，
     * 不能让人对着黑屏以为卡死了。 */
    progress(ZS_LOADING);
    /* 进店先拉一次清单: 内核里 INDEX 是 static, 上一次 store 留下的缓存会让
     * 改了服务器地址也还是旧画面。 */
    load_rows(true);
    EXIT = false;
    SEL = 0;
    OFF = 0;
    TAB = 0;

    /* 只在状态真变了才整屏重画。以前每个输入事件都重画一遍列表,
     * 在 UTM 的触摸屏上就是"手指一动整页闪一下"。 */
    let mut dirty = true;
    let mut pressed = 0;           /* 左键按下的沿: 按住不放不该连点好几次 */
    let mut right_pressed = 0;     /* 右键按下的沿 */

    loop {
        if dirty {
            build_view();
            draw();
            dirty = false;
        }

        let (mut t, mut key, mut ch, mut x, mut y, mut buttons, mut wheel) =
            (0i32, 0u32, 0i32, 0i32, 0i32, 0i32, 0i32);
        if wjz_ui_read(&mut t, &mut key, &mut ch, &mut x, &mut y,
                       &mut buttons, &mut wheel) != 0 { continue; }

        if t != 0 {
            let left = (buttons & 1) != 0;
            let right = (buttons & 2) != 0;
            if left && pressed == 0 {
                pressed = 1;
                click(x, y);
                /* 弹窗可能吞掉松开事件（尤其是用 Enter 关掉安装完成弹窗）；
                 * 这里主动复位按下沿，避免下一次点「运行」被误判成按住不放。 */
                pressed = 0;
                if EXIT { break; }
                dirty = true;          /* 可能开了弹窗或换了页, 整屏补一遍 */
            } else if !left {
                pressed = 0;
            }
            if right && right_pressed == 0 {
                right_pressed = 1;
                break;                 /* 右键 = 返回桌面 */
            } else if !right {
                right_pressed = 0;
            }
            if wheel != 0 && NVIEW > 0 {
                let mut k = SEL as i32;
                k += if wheel > 0 { -1 } else { 1 };
                if k < 0 { k = 0; }
                if k >= NVIEW as i32 { k = NVIEW as i32 - 1; }
                SEL = k as usize;
                let per = per_page(&layout());
                if SEL < OFF { OFF = SEL; }
                if SEL >= OFF + per { OFF = SEL + 1 - per; }
                dirty = true;
            }
            continue;
        }

        /* 方向键在 ch 里是哨兵值(0x81..0x88), keycode 则是 PS/2 扫描码;
         * 两种都认，键盘走哪条路都能用 */
        let up = ch == K_UP as i32 || key == 0x48;
        let down = ch == K_DOWN as i32 || key == 0x50;
        let home = ch == K_HOME as i32 || key == 0x47;
        let end = ch == K_END as i32 || key == 0x4F;

        if up {
            if NVIEW > 0 && SEL > 0 { SEL -= 1; }
            if SEL < OFF { OFF = SEL; }
            dirty = true;
        } else if down {
            if NVIEW > 0 && SEL + 1 < NVIEW { SEL += 1; }
            let per = per_page(&layout());
            if SEL >= OFF + per { OFF = SEL + 1 - per; }
            dirty = true;
        } else if home {
            SEL = 0; OFF = 0;
            dirty = true;
        } else if end {
            if NVIEW > 0 { SEL = NVIEW - 1; }
            let per = per_page(&layout());
            OFF = if NVIEW > per { NVIEW - per } else { 0 };
            dirty = true;
        } else if ch == 27 || ch == 3 {
            break;
        } else if ch == b'\n' as i32 || ch == b'\r' as i32 {
            activate(SEL);
            if EXIT { break; }
            dirty = true;
        } else if ch == b'r' as i32 || ch == b'R' as i32 {
            progress(ZS_LOADING);      /* 刷新要等 HTTP, 先给张卡 */
            load_rows(true);
            SEL = 0;
            OFF = 0;
            dirty = true;
        } else if ch == b'\t' as i32 {
            TAB = 1 - TAB;
            SEL = 0;
            OFF = 0;
            dirty = true;
        }
    }

    wjz_ui_leave();
}
