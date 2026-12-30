//! 用户态应用商店的支撑逻辑（索引 / 下载 / 安装）—— 来自原内核 lib.rs 的商店核心，
//! 改用 wjz_gui_client.c 提供的 syscall 封装访问网络和文件。
use crate::ffi::*;

pub(crate) const DEFAULT_HOST: &[u8] = b"http://10.0.2.2:8080";
const DEST_DISK: &[u8] = b"/mnt/apps";
const DEST_RAM: &[u8] = b"/tmp";
const MAX_PKG: usize = 512 * 1024;
const MAX_INDEX: usize = 16 * 1024;

pub(crate) const BUILTIN: &str = "\
\0sysinfo|系统信息|0.1.0|6.7 KB|内存、任务与时钟概览
hello|Hello|0.1.0|4.8 KB|最小的用户态程序
vm|虚拟机面板|0.1.0|9.9 KB|读 CPUID 与文件, 看自己跑在哪
";

pub(crate) static mut INDEX: [u8; MAX_INDEX] = [0; MAX_INDEX];
pub(crate) static mut INDEX_LEN: usize = 0;
pub(crate) static mut INDEX_REMOTE: i32 = 0;
extern "C" { static mut wjz_store_pkg: [u8; MAX_PKG]; }

pub(crate) unsafe fn index_bytes() -> &'static [u8] {
    let p = &raw const INDEX as *const u8;
    core::slice::from_raw_parts(p, INDEX_LEN)
}

fn zlen(buf: &[u8]) -> usize {
    let mut n = 0;
    while n < buf.len() && buf[n] != 0 { n += 1; }
    n
}
pub(crate) fn zput(dst: &mut [u8], s: &[u8]) {
    if dst.is_empty() { return; }
    let n = if s.len() >= dst.len() { dst.len() - 1 } else { s.len() };
    dst[..n].copy_from_slice(&s[..n]);
    dst[n] = 0;
}
pub(crate) fn zpush(dst: &mut [u8], s: &[u8]) {
    let n = zlen(dst);
    if n + 1 >= dst.len() { return; }
    let k = if s.len() > dst.len() - 1 - n { dst.len() - 1 - n } else { s.len() };
    dst[n..n + k].copy_from_slice(&s[..k]);
    dst[n + k] = 0;
}
fn cstr<'a>(p: *const u8) -> &'a [u8] {
    if p.is_null() { return &[]; }
    let mut n = 0usize;
    while n < 4096 && unsafe { *p.add(n) } != 0 { n += 1; }
    unsafe { core::slice::from_raw_parts(p, n) }
}

pub(crate) fn split5<'a>(line: &'a [u8], out: &mut [&'a [u8]; 5]) -> usize {
    let mut n = 0;
    let mut start = 0;
    for i in 0..line.len() {
        if line[i] == b'|' && n < 4 {
            out[n] = &line[start..i];
            n += 1;
            start = i + 1;
        }
    }
    out[n] = &line[start..];
    n + 1
}

pub(crate) fn field<'a>(parts: &[&'a [u8]; 5], i: usize) -> &'a [u8] {
    match parts.get(i) { Some(v) => v, None => &[] }
}

fn each_line<F: FnMut(&[u8])>(buf: &[u8], mut f: F) -> usize {
    let mut n = 0;
    let mut start = 0;
    let mut i = 0;
    while i <= buf.len() {
        if i == buf.len() || buf[i] == b'\n' || buf[i] == b'\r' {
            if i > start { f(&buf[start..i]); n += 1; }
            start = i + 1;
        }
        i += 1;
    }
    n
}

pub(crate) unsafe fn store_base() -> [u8; 128] {
    let mut b = [0u8; 128];
    let p = wjz_server();
    if !p.is_null() { zput(&mut b, cstr(p)); }
    if zlen(&b) == 0 { zput(&mut b, DEFAULT_HOST); }
    zpush(&mut b, b"/store");
    b
}

fn index_ok(buf: &[u8]) -> bool {
    let mut good = 0usize;
    let mut bad = 0usize;
    each_line(buf, |line| {
        let mut parts: [&[u8]; 5] = [&[]; 5];
        let n = split5(line, &mut parts);
        let id = field(&parts, 0);
        let id_ok = !id.is_empty()
            && id.iter().all(|c| c.is_ascii_lowercase() || c.is_ascii_digit() || *c == b'-' || *c == b'_' || *c == b'.');
        if n == 5 && id_ok { good += 1; } else { bad += 1; }
    });
    good > 0 && bad == 0
}

pub(crate) unsafe fn fetch_index() -> i32 {
    let base = store_base();
    let mut url = [0u8; 160];
    zput(&mut url, &base[..zlen(&base)]);
    zpush(&mut url, b"/index");
    let mut len: i32 = 0;
    let cap = MAX_INDEX as i32 - 1;
    let rc = wjz_http_get(url.as_ptr(), (&raw mut INDEX) as *mut u8, cap, &mut len);
    if rc == 0 && len > 0 {
        let got = core::slice::from_raw_parts((&raw const INDEX) as *const u8, len as usize);
        if index_ok(got) {
            INDEX_LEN = len as usize;
            (&raw mut INDEX as *mut u8).add(INDEX_LEN).write(0);
            INDEX_REMOTE = 1;
            return 0;
        }
    }
    INDEX_LEN = 0;
    INDEX_REMOTE = 0;
    -1
}

pub(crate) fn on_disk() -> bool { unsafe { wjz_ext2_ready() == 1 } }
pub(crate) fn dest() -> &'static [u8] { if on_disk() { DEST_DISK } else { DEST_RAM } }
fn is_net() -> bool { unsafe { wjz_net_ready() == 1 } }

pub(crate) unsafe fn install_pkg(id: &[u8]) -> i32 {
    if id.is_empty() { return -2; }
    /* 所有商店应用都必须从服务器下载，不再回退到镜像自带的 /pkg */
    if !is_net() { return -1; }
    let mut len: i32 = 0;
    let base = store_base();
    let mut url = [0u8; 160];
    zput(&mut url, &base[..zlen(&base)]);
    zpush(&mut url, b"/");
    zpush(&mut url, id);
    zpush(&mut url, b".elf");
    let pkg = (&raw mut wjz_store_pkg) as *mut u8;
    let rc = wjz_http_get(url.as_ptr(), pkg, MAX_PKG as i32 - 1, &mut len);
    if rc != 0 || len <= 0 { return -5; }
    let p = (&raw const wjz_store_pkg) as *const u8;
    if len < 4 || core::slice::from_raw_parts(p, 4) != b"\x7fELF" { return -3; }
    let mut path = [0u8; 96];
    zput(&mut path, dest());
    zpush(&mut path, b"/");
    zpush(&mut path, id);
    zpush(&mut path, b".elf");
    if wjz_save_file(path.as_ptr(), (&raw const wjz_store_pkg) as *const u8, len) == 0 { 0 } else { -4 }
}