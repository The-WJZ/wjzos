//! 计算器 —— 整数计算器（原生桌面内应用）。

use crate::ui::*;

const T_CALC_NOTE: &[u8] = "整数计算 · Enter 等于 · C 清空\0".as_bytes();

pub(crate) struct CalcApp {
    pub(crate) cur: i64,
    pub(crate) acc: i64,
    pub(crate) op: u8,
    pub(crate) fresh: bool,
    pub(crate) err: bool,
}

impl CalcApp {
    pub(crate) const fn new() -> CalcApp {
        CalcApp { cur: 0, acc: 0, op: 0, fresh: true, err: false }
    }

    fn clear(&mut self) {
        self.cur = 0;
        self.acc = 0;
        self.op = 0;
        self.fresh = true;
        self.err = false;
    }

    fn apply(&mut self) {
        if self.op == 0 { self.acc = self.cur; return; }
        let a = self.acc; let b = self.cur;
        let r = match self.op {
            b'+' => a.saturating_add(b),
            b'-' => a.saturating_sub(b),
            b'*' => a.saturating_mul(b),
            b'/' => {
                if b == 0 { self.err = true; 0 } else { a / b }
            }
            _ => b,
        };
        self.cur = r;
        self.acc = r;
    }

    fn digit(&mut self, digit: i64) {
        if self.err { self.clear(); }
        if self.fresh {
            self.cur = digit;
            self.fresh = false;
        } else if self.cur >= -99999999 && self.cur <= 99999999 {
            self.cur = self.cur * 10 + digit;
        }
    }

    pub(crate) fn press(&mut self, ch: u8) {
        if ch >= b'0' && ch <= b'9' {
            self.digit((ch - b'0') as i64);
        } else if ch == b'+' || ch == b'-' || ch == b'*' || ch == b'/' {
            if self.err { return; }
            if self.op != 0 && !self.fresh { self.apply(); }
            else { self.acc = self.cur; }
            if !self.err {
                self.op = ch;
                self.fresh = true;
            }
        } else if ch == b'=' || ch == b'\r' || ch == b'\n' {
            if self.err { return; }
            if self.op != 0 {
                self.apply();
                self.op = 0;
                self.fresh = true;
            }
        } else if ch == b'c' || ch == b'C' {
            self.clear();
        } else if ch == 127 || ch == 8 {
            if !self.err && !self.fresh {
                self.cur /= 10;
                if self.cur == 0 { self.fresh = true; }
            }
        }
    }

    pub(crate) unsafe fn paint(&self, g: &Geo, clock: &Clock) {
        let w = g.w; let h = g.h;
        fill(0, 0, w, h, 0x0E1015);
        draw_appbar(g, "计算器\0".as_bytes(), true, clock, false);
        /* 显示区 */
        let mut buf = [0u8; 24];
        if self.err {
            let err = "错误\0".as_bytes();
            let tw = txt_w(err, 3);
            txt_b(w - 50 - tw, 78, err, 3, 0xFF9F0A);
        } else {
            i64_to_buf(self.cur, &mut buf);
            let n = zlen_buf(&buf);
            let sc = if n > 8 { 3 } else { 4 };
            let tw = txt_w(&buf[..n + 1], sc);
            txt_b(w - 50 - tw, 76, &buf[..n + 1], sc, WHITE);
        }
        /* 运算符小标 */
        if self.op != 0 && !self.err {
            let mut opb = [0u8; 2];
            opb[0] = self.op; opb[1] = 0;
            txt(w - 54, 150, &opb, 1, 0xFF9F0A);
        }

        /* 按钮 4x5 */
        const LABELS: [[&[u8]; 4]; 5] = [
            ["C\0".as_bytes(), "+/-\0".as_bytes(), "%\0".as_bytes(), "/\0".as_bytes()],
            ["7\0".as_bytes(), "8\0".as_bytes(), "9\0".as_bytes(), "*\0".as_bytes()],
            ["4\0".as_bytes(), "5\0".as_bytes(), "6\0".as_bytes(), "-\0".as_bytes()],
            ["1\0".as_bytes(), "2\0".as_bytes(), "3\0".as_bytes(), "+\0".as_bytes()],
            ["0\0".as_bytes(), "00\0".as_bytes(), "=\0".as_bytes(), "=\0".as_bytes()],
        ];
        let bw = 96; let bh = 62; let gap = 14;
        let grid_w = 4 * bw + 3 * gap;
        let x0 = (w - grid_w) / 2;
        let y0 = 176;
        let mut r = 0i32;
        while r < 5 {
            let mut c = 0i32;
            while c < 4 {
                let x = x0 + c * (bw + gap);
                let y = y0 + r * (bh + gap);
                let lbl = LABELS[r as usize][c as usize];
                let is_op = c == 3 || (r == 4 && (c == 2 || c == 3));
                let is_top = r == 0;
                let (ct, cb, col) = if is_op { (0xFFB13B, 0xF08A00, WHITE) }
                    else if is_top { (0xB4B8C2, 0x8F949F, 0x15171D) }
                    else { (0x30343F, 0x242832, WHITE) };
                rrect_grad(x, y, bw, bh, 20, ct, cb);
                let ll = zlen_buf(lbl);
                let ls = core::slice::from_raw_parts(lbl.as_ptr(), ll);
                let sc = if ll == 1 { 2 } else { 1 };
                let tw = txt_w(ls, sc);
                let th = if sc == 2 { 32 } else { 16 };
                txt(x + (bw - tw) / 2, y + (bh - th) / 2, ls, sc, col);
                c += 1;
            }
            r += 1;
        }
        let hint_w = txt_w(T_CALC_NOTE, 1);
        txt((w - hint_w) / 2, h - 58, T_CALC_NOTE, 1, 0x7F879B);
        draw_home_indicator(g, true);
    }

    pub(crate) fn click(&mut self, g: &Geo, x: i32, y: i32) {
        let w = g.w;
        let bw = 96; let bh = 62; let gap = 14;
        let grid_w = 4 * bw + 3 * gap;
        let x0 = (w - grid_w) / 2;
        let y0 = 176;
        if x < x0 || y < y0 { return; }
        let c = (x - x0) / (bw + gap);
        let r = (y - y0) / (bh + gap);
        if c >= 0 && c < 4 && r >= 0 && r < 5 {
            let bx = x0 + c * (bw + gap);
            let by = y0 + r * (bh + gap);
            if x - bx >= bw || y - by >= bh { return; }
            let key: u8 = match (r, c) {
                (0, 0) => b'C', (0, 1) => b'c', (0, 2) => b'%', (0, 3) => b'/',
                (1, 0) => b'7', (1, 1) => b'8', (1, 2) => b'9', (1, 3) => b'*',
                (2, 0) => b'4', (2, 1) => b'5', (2, 2) => b'6', (2, 3) => b'-',
                (3, 0) => b'1', (3, 1) => b'2', (3, 2) => b'3', (3, 3) => b'+',
                (4, 0) => b'0', (4, 1) => b'o', (4, 2) => b'=', (4, 3) => b'=',
                _ => 0,
            };
            if key == b'o' {
                self.digit(0); self.digit(0);
            } else if key == b'%' {
                self.clear();
            } else if key == b'c' {
                self.cur = -self.cur;
            } else if key != 0 {
                self.press(key);
            }
        }
    }
}

fn i64_to_buf(mut v: i64, out: &mut [u8; 24]) -> usize {
    let mut tmp = [0u8; 24];
    let mut k = 0usize;
    let neg = v < 0;
    if neg { if v == i64::MIN { v = i64::MAX; } else { v = -v; } }
    if v == 0 { tmp[0] = b'0'; k = 1; }
    while v > 0 && k < 23 { tmp[k] = b'0' + (v % 10) as u8; v /= 10; k += 1; }
    let mut o = 0usize;
    if neg { out[o] = b'-'; o += 1; }
    while k > 0 { k -= 1; out[o] = tmp[k]; o += 1; }
    out[o] = 0;
    o
}