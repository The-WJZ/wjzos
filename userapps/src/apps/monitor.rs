//! 系统监视器（Rust 用户态独立进程）。
//!
//! 通过只读 syscall 48（WJZ_SYS_MON_INFO）取内核任务表 / 内存统计快照，
//! 不直接访问帧缓冲、不碰其他进程地址空间。显示：内存总量 / 已用 / 空闲 / 堆用量，
//! 以及进程列表（PID、PPID、状态、RSS KB、CPU ms、名称）。Esc / 关闭退出。
//!
//! 数据全部来自内核快照；任何字段取不到时显示 0 / 空名，不写死。

use crate::ffi::*;
use crate::ui::*;

const PAGE_KB: i32 = 4; /* WJZKERNEL_PAGE_SIZE 4096 B = 4 KB */

#[repr(C)]
struct MonHeader {
    task_count: u32,
    total_pages: u32,
    free_pages: u32,
    heap_used: u32,
    heap_total: u32,
    pad: u32,
}

#[repr(C)]
struct MonTask {
    pid: u32,
    ppid: u32,
    state: u32,
    rss_kb: u32,
    cpu_ms: u32,
    name: [u8; 24],
}

const MAX_TASKS: usize = 16;
const HDR_LEN: usize = 24;
const TASK_LEN: usize = 44;
const BUF_LEN: usize = HDR_LEN + MAX_TASKS * TASK_LEN;

#[repr(C, align(4))]
struct MonBuf { raw: [u8; BUF_LEN] }
static mut MON_BUF: MonBuf = MonBuf { raw: [0u8; BUF_LEN] };

fn state_name(state: u32) -> &'static [u8] {
    match state {
        0 => "运行\0".as_bytes(),
        1 => "就绪\0".as_bytes(),
        2 => "阻塞\0".as_bytes(),
        3 => "僵尸\0".as_bytes(),
        _ => "结束\0".as_bytes(),
    }
}

pub(crate) struct MonitorApp {
    pub(crate) total_kb: i32,
    pub(crate) used_kb: i32,
    pub(crate) free_kb: i32,
    pub(crate) heap_used: i32,
    pub(crate) heap_total: i32,
    pub(crate) n: usize,
}

impl MonitorApp {
    pub(crate) const fn new() -> MonitorApp {
        MonitorApp { total_kb: 0, used_kb: 0, free_kb: 0, heap_used: 0, heap_total: 0, n: 0 }
    }

    /// 从 syscall 48 取快照，解析到自身字段。
    pub(crate) fn refresh(&mut self) {
        let rc = unsafe { wjz_mon_info(MON_BUF.raw.as_mut_ptr(), BUF_LEN as i32) };
        if rc <= 0 {
            self.n = 0;
            return;
        }
        let h = unsafe { &*(MON_BUF.raw.as_ptr() as *const MonHeader) };
        let total = h.total_pages as i32 * PAGE_KB;
        let free = h.free_pages as i32 * PAGE_KB;
        self.total_kb = total;
        self.free_kb = free;
        self.used_kb = if total > free { total - free } else { 0 };
        self.heap_used = h.heap_used as i32 / 1024;
        self.heap_total = h.heap_total as i32 / 1024;
        let tcount = h.task_count as usize;
        self.n = if tcount > MAX_TASKS { MAX_TASKS } else { tcount };
    }

    /// 取第 i 个任务的快照字段（i < n）。
    unsafe fn task(i: usize) -> MonTask {
        let base = HDR_LEN + i * TASK_LEN;
        let p = MON_BUF.raw.as_ptr().add(base) as *const MonTask;
        core::ptr::read(p)
    }

    pub(crate) unsafe fn paint(&self, g: &Geo, clock: &Clock) {
        let w = g.w;
        let h = g.h;
        fill(0, 0, w, h, 0x0E1015);
        draw_appbar(g, "系统监视器\0".as_bytes(), true, clock, false);

        /* 内存汇总卡 */
        let card_x = 24;
        let card_w = w - 48;
        rrect_grad(card_x, 62, card_w, 116, 18, 0x1C2130, 0x151824);

        let mut b = SBuf::new();
        b.s("内存\0".as_bytes());
        txt_p(card_x + 20, 74, b.p(), 1, 0xAEB7CB);

        /* 三列：总量 / 已用 / 空闲 */
        let col_w = card_w / 3;
        mem_col(card_x + col_w * 0 + 12, 96, "总量\0".as_bytes(), self.total_kb);
        mem_col(card_x + col_w * 1 + 12, 96, "已用\0".as_bytes(), self.used_kb);
        mem_col(card_x + col_w * 2 + 12, 96, "空闲\0".as_bytes(), self.free_kb);

        /* 堆用量 */
        let mut hb = SBuf::new();
        hb.s("堆(KB)\0".as_bytes());
        txt_p(card_x + 20, 150, hb.p(), 1, 0x7F879B);
        let mut hv = SBuf::new();
        hv.i(self.heap_used, 0);
        hv.s(" / ".as_bytes());
        hv.i(self.heap_total, 0);
        let hvw = hv.tw();
        txt_p(card_x + card_w - 20 - hvw, 150, hv.p(), 1, WHITE);

        /* 进程列表表头 */
        let head_y = 196;
        txt(24, head_y, "PID\0".as_bytes(), 1, 0x7F879B);
        txt(96, head_y, "PPID\0".as_bytes(), 1, 0x7F879B);
        txt(168, head_y, "状态\0".as_bytes(), 1, 0x7F879B);
        txt(264, head_y, "RSS KB\0".as_bytes(), 1, 0x7F879B);
        txt(360, head_y, "CPU ms\0".as_bytes(), 1, 0x7F879B);
        txt(460, head_y, "名称\0".as_bytes(), 1, 0x7F879B);
        fill(24, head_y + 20, w - 48, 1, 0x2B3040);

        if self.n == 0 {
            txt(24, head_y + 40, "没有任务\0".as_bytes(), 1, 0x7F879B);
        } else {
            let mut i = 0;
            while i < self.n {
                let row_y = head_y + 30 + i as i32 * 30;
                if row_y > h - 56 { break; }
                let t = unsafe { Self::task(i) };
                let mut pid = SBuf::new(); pid.i(t.pid as i32, 0);
                txt_p(24, row_y, pid.p(), 1, WHITE);
                let mut ppid = SBuf::new(); ppid.i(t.ppid as i32, 0);
                txt_p(96, row_y, ppid.p(), 1, WHITE);
                txt(168, row_y, state_name(t.state), 1, 0xA8C7FF);
                let mut rss = SBuf::new(); rss.i(t.rss_kb as i32, 0);
                txt_p(264, row_y, rss.p(), 1, WHITE);
                let mut cpu = SBuf::new(); cpu.i(t.cpu_ms as i32, 0);
                txt_p(360, row_y, cpu.p(), 1, WHITE);
                let nm = core::slice::from_raw_parts(t.name.as_ptr(), 23);
                let mut end = 0;
                while end < 23 && nm[end] != 0 { end += 1; }
                txt(460, row_y, &nm[..end], 1, WHITE);
                i += 1;
            }
        }

        let mut foot = SBuf::new();
        foot.s("Esc 退出 · 数据来自内核实时快照\0".as_bytes());
        let fw = foot.tw();
        txt_p((w - fw) / 2, h - 40, foot.p(), 1, 0x7F879B);
        draw_home_indicator(g, true);
    }
}

unsafe fn mem_col(x: i32, y: i32, label: &[u8], kb: i32) {
    let mut lb = SBuf::new();
    lb.s(label);
    txt(x, y, label, 1, 0x7F879B);
    let mut vv = SBuf::new();
    vv.i(kb, 0);
    vv.s(" KB".as_bytes());
    txt_p(x, y + 18, vv.p(), 2, WHITE);
}
