//! 备忘录 —— 纯文本编辑器（原生桌面内应用）。
//!
//! 自己持有文本缓冲与保存状态，路径选择、文件读取、磁盘写入都封在本模块内。

use crate::ffi::*;
use crate::ui::*;

static mut LINE_BUF: [u8; 512] = [0; 512];
static mut WRAP_LINES: [(usize, usize); 128] = [(0, 0); 128];

pub(crate) struct NotesApp {
    pub(crate) buf: [u8; 2048],
    pub(crate) len: usize,
    ready: bool,
    pub(crate) dirty: bool,
    pub(crate) status: [u8; 64],
    pub(crate) status_t: i32,
}

impl NotesApp {
    pub(crate) const fn new() -> NotesApp {
        NotesApp { buf: [0; 2048], len: 0, ready: false, dirty: false, status: [0; 64], status_t: 0 }
    }

    unsafe fn path_ptr(&self) -> *const u8 {
        if wjz_ext2_ready() != 0 { b"/mnt/notes.txt\0".as_ptr() } else { b"/tmp/notes.txt\0".as_ptr() }
    }

    pub(crate) unsafe fn init(&mut self) {
        if self.ready { return; }
        let mut n = 0i32;
        let rc = wjz_load_file(self.path_ptr(), self.buf.as_mut_ptr(), 2047, &mut n);
        if rc == 0 && n > 0 {
            self.len = n as usize;
        } else {
            let sample = "WJZOS 备忘录\n\n- 点右上角保存，重启后还在\n- 点顶栏「控制中心」可关闭当前软件\n- 点左上角「桌面」或底部 Home 条回桌面\n\n在这里输入…\n";
            let sb = sample.as_bytes();
            let mut k = 0usize;
            while k < sb.len() && k < 2000 { self.buf[k] = sb[k]; k += 1; }
            self.len = k;
        }
        self.ready = true;
        self.dirty = false;
        put_msg(&mut self.status, "编辑中 · 点保存写入磁盘\0".as_bytes());
        self.status_t = 0;
    }

    pub(crate) unsafe fn save(&mut self) {
        let rc = wjz_save_file(self.path_ptr(), self.buf.as_ptr(), self.len as i32);
        if rc == 0 {
            self.dirty = false;
            if wjz_ext2_ready() != 0 {
                put_msg(&mut self.status, "已保存到 /mnt/notes.txt\0".as_bytes());
            } else {
                put_msg(&mut self.status, "已保存到 /tmp/notes.txt（无磁盘）\0".as_bytes());
            }
        } else {
            put_msg(&mut self.status, "保存失败：没有可写磁盘\0".as_bytes());
        }
        self.status_t = wjz_ui_now_ms();
    }

    pub(crate) unsafe fn open_external(&mut self, path: *const u8) {
        let mut n = 0i32;
        let rc = wjz_load_file(path, self.buf.as_mut_ptr(), 2047, &mut n);
        if rc == 0 && n > 0 {
            self.len = n as usize;
            self.dirty = false;
            put_msg(&mut self.status, "已打开文件\0".as_bytes());
        } else {
            self.len = 0;
            put_msg(&mut self.status, "文件为空或无法读取\0".as_bytes());
        }
        self.ready = true;
        self.status_t = wjz_ui_now_ms();
    }

    /* 把文本按宽度折行，返回行数；每一行是 buf 的 (start,end) */
    unsafe fn wrap_text(&self, maxw: i32, out: &mut [(usize, usize); 128]) -> usize {
        let text = &self.buf[..self.len];
        let mut nlines = 0usize;
        let mut ls = 0usize;
        let len = text.len();
        while ls <= len && nlines < out.len() {
            let mut cur_end = ls;
            let mut i = ls;
            while i < len && text[i] != b'\n' {
                let mut ce = i + 1;
                if text[i] & 0xE0 == 0xC0 { ce = i + 2; }
                else if text[i] & 0xF0 == 0xE0 { ce = i + 3; }
                else if text[i] & 0xF8 == 0xF0 { ce = i + 4; }
                if ce > len { ce = len; }
                let seg = ce - ls;
                let mut k = 0usize;
                while k < seg && k < LINE_BUF.len() - 1 { LINE_BUF[k] = text[ls + k]; k += 1; }
                LINE_BUF[k] = 0;
                let w = wjz_ui_text_w(LINE_BUF.as_ptr(), 1);
                if w > maxw && cur_end > ls { break; }
                cur_end = ce;
                i = ce;
            }
            out[nlines] = (ls, cur_end);
            nlines += 1;
            if i < len && text[i] == b'\n' {
                ls = i + 1;
            } else {
                break;
            }
        }
        nlines
    }

    pub(crate) unsafe fn paint(&self, g: &Geo, clock: &Clock) {
        let w = g.w; let h = g.h;
        fill(0, 0, w, h, 0xFDFAF0);
        draw_appbar(g, "备忘录\0".as_bytes(), false, clock, true);
        /* 纸张装饰边 */
        fill(0, APPBAR_H, 36, h - APPBAR_H, 0xFFF6DC);
        fill(36, APPBAR_H, 1, h - APPBAR_H, 0xF0E2BC);

        let text = &self.buf[..self.len];
        let x0 = 74; let maxw = w - x0 - 54;
        let y0 = APPBAR_H + 22;
        let lineh = 27;
        let status_h = 34;
        let maxlines = ((h - y0 - status_h - 18) / lineh) as usize;
        let nl = self.wrap_text(maxw, &mut WRAP_LINES);
        let start_line = if nl > maxlines { nl - maxlines } else { 0 };

        let mut ln = start_line;
        let mut last_x = x0;
        let mut last_y = y0;
        while ln < nl {
            let (a, b) = WRAP_LINES[ln];
            let seg = b - a;
            let mut k = 0usize;
            while k < seg && k < LINE_BUF.len() - 1 { LINE_BUF[k] = text[a + k]; k += 1; }
            LINE_BUF[k] = 0;
            let y = y0 + (ln - start_line) as i32 * lineh;
            txt_p(x0, y, LINE_BUF.as_ptr(), 1, 0x2C2A2A);
            last_x = x0 + wjz_ui_text_w(LINE_BUF.as_ptr(), 1) + 3;
            last_y = y;
            ln += 1;
        }
        if nl == 0 {
            txt(x0, y0, "开始输入…\0".as_bytes(), 1, 0x9A958A);
            last_x = x0; last_y = y0;
        }
        if last_x + 12 > x0 + maxw { last_x = x0; last_y += lineh; }
        /* 光标 */
        fill(last_x, last_y + 2, 2, 19, 0xE8900A);

        /* 底部状态 */
        fill(0, h - status_h, w, status_h, 0xFBF3DD);
        fill(0, h - status_h, w, 1, 0xEBDCB6);
        let sl = zlen_buf(&self.status);
        let ss = core::slice::from_raw_parts(self.status.as_ptr(), sl);
        txt(46, h - 23, ss, 1, if self.dirty { 0xC06A00 } else { 0x6E6759 });
        let nh = "Enter 换行  Backspace 删除  Esc 回桌面\0".as_bytes();
        let nhw = txt_w(nh, 1);
        txt(w - nhw - 18, h - 23, nh, 1, 0x8E8674);
        draw_home_indicator(g, false);
    }

    pub(crate) fn key(&mut self, ch: i32) {
        if ch >= 32 && ch < 127 {
            if self.len < self.buf.len() - 1 {
                self.buf[self.len] = ch as u8;
                self.len += 1;
                self.dirty = true;
                put_msg(&mut self.status, "编辑中 · 点右上角保存\0".as_bytes());
            }
        } else if ch == '\r' as i32 || ch == '\n' as i32 {
            if self.len < self.buf.len() - 1 {
                self.buf[self.len] = b'\n';
                self.len += 1;
                self.dirty = true;
            }
        } else if ch == 127 || ch == 8 {
            if self.len > 0 {
                self.len -= 1;
                while self.len > 0 && (self.buf[self.len] & 0xC0) == 0x80 {
                    self.len -= 1;
                }
                self.dirty = true;
                put_msg(&mut self.status, "编辑中 · 点右上角保存\0".as_bytes());
            }
        }
    }

    /* 虚拟键盘 / 通用通道投递整串 UTF-8（不拆单字节）；len<=0 时 ch 为控制码 */
    pub(crate) fn commit_text(&mut self, ptr: *const u8, len: i32, ch: i32) {
        if len <= 0 {
            self.key(ch);
            return;
        }
        let s = unsafe { core::slice::from_raw_parts(ptr, len as usize) };
        let cap = self.buf.len() - 1;
        if self.len + s.len() > cap { return; }
        for &b in s {
            self.buf[self.len] = b;
            self.len += 1;
        }
        self.dirty = true;
        put_msg(&mut self.status, "编辑中 · 点右上角保存\0".as_bytes());
    }
}