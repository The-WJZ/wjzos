//! 文件 —— 只读文件浏览器（原生桌面内应用）。
//!
//! 自己持有目录路径、条目表和滚动状态；打开文本文件时不直接碰备忘录的内部缓冲，
//! 而是把完整路径交回桌面壳，由桌面壳转交备忘录应用。

use crate::ffi::*;
use crate::ui::*;

#[derive(Clone, Copy)]
struct FEnt {
    name: [u8; 40],
    is_dir: bool,
    is_elf: bool,
}
const FENT_EMPTY: FEnt = FEnt { name: [0; 40], is_dir: false, is_elf: false };

pub(crate) struct FilesApp {
    pub(crate) sel: i32,
    pub(crate) scroll: i32,
    pub(crate) n: i32,
    pub(crate) msg: [u8; 64],
    path: [u8; 96],
    ents: [FEnt; 40],
    started: bool,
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

impl FilesApp {
    pub(crate) const fn new() -> FilesApp {
        FilesApp {
            sel: 0, scroll: 0, n: 0, msg: [0; 64],
            path: [0; 96], ents: [FENT_EMPTY; 40], started: false,
        }
    }

    pub(crate) unsafe fn ensure_started(&mut self) {
        if self.started { return; }
        self.path[0] = b'/'; self.path[1] = 0;
        self.started = true;
        self.load();
    }

    fn path_ptr(&self) -> *const u8 { self.path.as_ptr() }

    fn load(&mut self) {
        let mut n = 0usize;
        if zlen_buf(&self.path) > 1 {
            let mut nm = [0u8; 40];
            nm[0] = b'.'; nm[1] = b'.';
            self.ents[n] = FEnt { name: nm, is_dir: true, is_elf: false };
            n += 1;
        }
        let mut idx = 0i32;
        while n < self.ents.len() - 1 && idx < 256 {
            let mut nm = [0u8; 40];
            let mut is_dir = 0i32;
            let rc = unsafe { wjz_ui_vfs_listdir(self.path_ptr(), idx, nm.as_mut_ptr(), 40, &mut is_dir) };
            if rc != 0 { break; }
            idx += 1;
            if nm[0] == 0 { continue; }
            let nl = zlen_buf(&nm);
            let mut is_elf = false;
            if nl >= 4 {
                is_elf = nm[nl - 4] == b'.' && nm[nl - 3] == b'e' && nm[nl - 2] == b'l' && nm[nl - 1] == b'f';
            }
            self.ents[n] = FEnt { name: nm, is_dir: is_dir == 1, is_elf };
            n += 1;
        }
        /* 目录排前面，再按名字排序（插入排序，n 很小） */
        let mut i = 1usize;
        while i < n {
            let key = self.ents[i];
            let mut j = i;
            while j > 0 {
                let a = self.ents[j - 1];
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
                self.ents[j] = self.ents[j - 1];
                j -= 1;
            }
            self.ents[j] = key;
            i += 1;
        }
        self.n = n as i32;
        if self.sel >= self.n { self.sel = self.n - 1; }
        if self.sel < 0 { self.sel = 0; }
        self.scroll = 0;
    }

    fn go_parent(&mut self) -> bool {
        let mut n = zlen_buf(&self.path);
        if n <= 1 { return false; }
        while n > 1 && self.path[n - 1] != b'/' { n -= 1; }
        if n > 1 { n -= 1; }
        self.path[n] = 0;
        self.load();
        true
    }

    fn set_path(&mut self, p: &[u8]) {
        put_msg(&mut self.path, p);
        self.sel = 0;
        self.scroll = 0;
        self.msg[0] = 0;
        self.load();
    }

    fn append_path(&mut self, name: &[u8]) {
        let mut cur = zlen_buf(&self.path);
        if cur > 1 && cur + 1 < self.path.len() {
            self.path[cur] = b'/'; cur += 1;
        }
        let mut k = 0usize;
        while k < name.len() && name[k] != 0 && cur + 1 < self.path.len() {
            self.path[cur] = name[k]; cur += 1; k += 1;
        }
        self.path[cur] = 0;
        self.sel = 0;
        self.scroll = 0;
        self.msg[0] = 0;
        self.load();
    }

    /// 打开当前选中项。返回 true 时 `note_path` 是应交给备忘录的文本文件路径。
    fn open_selected(&mut self, note_path: &mut [u8; 128]) -> bool {
        if self.sel < 0 || self.sel >= self.n { return false; }
        let ent = self.ents[self.sel as usize];
        if ent.name[0] == b'.' && ent.name[1] == b'.' {
            self.go_parent();
            return false;
        }
        if ent.is_dir {
            self.append_path(&ent.name);
            return false;
        }
        let mut full = [0u8; 128];
        let mut k = 0usize;
        let plen = zlen_buf(&self.path);
        while k < plen && k < 100 { full[k] = self.path[k]; k += 1; }
        if k > 1 { full[k] = b'/'; k += 1; }
        let mut j = 0usize;
        while j < 40 && ent.name[j] != 0 && k < 126 { full[k] = ent.name[j]; k += 1; j += 1; }
        full[k] = 0;

        if name_is_text(&ent.name) {
            note_path.copy_from_slice(&full);
            return true;
        } else if ent.is_elf {
            put_msg(&mut self.msg, "ELF 程序 — 可在终端运行\0".as_bytes());
        } else {
            put_msg(&mut self.msg, &full);
        }
        false
    }

    pub(crate) unsafe fn paint(&mut self, g: &Geo, clock: &Clock) {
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
            let cur = self.path[..plen] == path[..plen] && self.path[plen] == 0;
            if cur { rrect_grad(10, y, 168, 32, 9, 0xCFE0FF, 0xBFD5FF); }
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
        let pl = zlen_buf(&self.path);
        let pstr = core::slice::from_raw_parts(self.path.as_ptr(), pl);
        txt(px, py, pstr, 1, INK);

        /* 条目列表 */
        let list_y = APPBAR_H + 48;
        let row_h = 40;
        let bottom_reserve = 46;
        let mut visible = (h - list_y - bottom_reserve) / row_h;
        if visible < 1 { visible = 1; }
        let max_scroll = if self.n > visible { self.n - visible } else { 0 };
        if self.scroll > max_scroll { self.scroll = max_scroll; }
        if self.scroll < 0 { self.scroll = 0; }
        let mut r = 0i32;
        while r < visible && self.scroll + r < self.n {
            let idx = (self.scroll + r) as usize;
            let ent = self.ents[idx];
            let y = list_y + r * row_h;
            let sel = self.sel == self.scroll + r;
            if sel { rrect_grad(208, y + 2, w - 232, row_h - 4, 9, 0xDCE8FF, 0xD3E1FF); }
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
        if self.n == 0 { txt(px, list_y + 10, "这个目录是空的\0".as_bytes(), 1, SUBINK); }

        /* 滚动条 */
        if self.n > visible {
            let track_y = list_y; let track_h = visible * row_h;
            fill(w - 14, track_y, 5, track_h, 0xD7DEEA);
            let th = track_h * visible / self.n;
            let ty = track_y + (track_h - th) * self.scroll / if max_scroll > 0 { max_scroll } else { 1 };
            rrect_grad(w - 14, ty, 5, th, 2, 0xA7B3C7, 0x8E9BB3);
        }

        /* 底部提示 */
        fill(188, h - 34, w - 188, 34, 0xF8FAFE);
        fill(188, h - 34, w - 188, 1, 0xD9E0EC);
        if self.msg[0] != 0 {
            let ml = zlen_buf(&self.msg);
            let ms = core::slice::from_raw_parts(self.msg.as_ptr(), ml);
            txt(212, h - 23, ms, 1, 0x1248B8);
        } else {
            txt(212, h - 23, "↑↓ 选择   Enter/左键 打开   Backspace 返回上级   Esc 回桌面\0".as_bytes(), 1, SUBINK);
        }
        draw_home_indicator(g, false);
    }

    pub(crate) unsafe fn click(&mut self, g: &Geo, x: i32, y: i32, note_path: &mut [u8; 128]) -> bool {
        let _ = g;
        if x < 188 && y >= APPBAR_H {
            const PLACES: [&[u8]; 6] = [b"/\0", b"/mnt\0", b"/mnt/apps\0", b"/tmp\0", b"/etc\0", b"/pkg\0"];
            let i = (y - APPBAR_H - 18) / 38;
            if i >= 0 && i < 6 && y >= APPBAR_H + 18 {
                let p = PLACES[i as usize];
                let pl = zlen_buf(p);
                self.set_path(&p[..pl]);
            }
            return false;
        }
        let list_y = APPBAR_H + 48;
        let row_h = 40;
        if y >= list_y && x >= 208 {
            let r = (y - list_y) / row_h;
            let idx = self.scroll + r;
            if idx >= 0 && idx < self.n {
                self.sel = idx;
                return self.open_selected(note_path);
            }
        }
        false
    }

    pub(crate) unsafe fn key(&mut self, ch: i32, note_path: &mut [u8; 128]) -> bool {
        if self.n <= 0 { return false; }
        let list_y = APPBAR_H + 48;
        let mut visible = (SH - list_y - 46) / 40;
        if visible < 1 { visible = 1; }
        if ch == 0x81 || ch == 0x82 {
            let dir = if ch == 0x81 { -1 } else { 1 };
            let mut s = self.sel + dir;
            if s < 0 { s = self.n - 1; }
            if s >= self.n { s = 0; }
            self.sel = s;
            if self.sel < self.scroll { self.scroll = self.sel; }
            if self.sel >= self.scroll + visible { self.scroll = self.sel - visible + 1; }
        } else if ch == '\r' as i32 || ch == '\n' as i32 || ch == 32 {
            return self.open_selected(note_path);
        } else if ch == 127 || ch == 8 {
            self.go_parent();
        } else if ch == 'r' as i32 || ch == 'R' as i32 {
            self.load();
        }
        false
    }

    pub(crate) fn wheel(&mut self, delta: i32) {
        if self.n <= 0 { return; }
        let dir = if delta > 0 { -1 } else { 1 };
        let mut s = self.sel + dir;
        if s < 0 { s = self.n - 1; }
        if s >= self.n { s = 0; }
        self.sel = s;
        let list_y = APPBAR_H + 48;
        let mut visible = unsafe { (SH - list_y - 46) / 40 };
        if visible < 1 { visible = 1; }
        if self.sel < self.scroll { self.scroll = self.sel; }
        if self.sel >= self.scroll + visible { self.scroll = self.sel - visible + 1; }
    }
}