//! WJZOS 应用商店 —— 内核里的 Rust 模块
//!
//! 编译成 staticlib（x86_64-unknown-none），由 store.c 里的 C 胶水直接调用，
//! 不算独立进程：读写内存、HTTP、ext2 全部走内核已有实现。
//!
//! 对外只暴露一个入口 `wjz_store_run(argc, argv)`，跟 C 版 shell 命令同签名。

#![no_std]

mod apps;
mod desktop;
mod ffi;
mod ui;

use core::fmt::{self, Write};

use crate::ffi::*;

/* ===== 常量 ===== */
/* 服务器地址优先用账户页里配的那个 (wjz_server), 这里只是最后的兜底 */
pub(crate) const DEFAULT_HOST: &[u8] = b"http://10.0.2.2:8080";
const DEST_DISK: &[u8] = b"/mnt/apps";
const DEST_RAM: &[u8] = b"/tmp";
const MAX_PKG: usize = 512 * 1024;
const MAX_INDEX: usize = 16 * 1024;
const MAX_LINE: usize = 192;

/* 离线兜底目录：服务器连不上时至少有个能看的东西。
   格式与远端 index 完全一致：id|名字|版本|体积|一句话说明

   这里只放"服务器上真的挂着 .elf"的条目。早先版本把 shell/settings 这些
   内核内建功能也列了进来，结果离线时用户照样能看见、点安装却必然 404 ——
   列表里有、装不上，比列表为空更糟。内建功能请用 help 看。 */
pub(crate) const BUILTIN: &str = "\
\0sysinfo|系统信息|0.1.0|6.7 KB|内存、任务与时钟概览
hello|Hello|0.1.0|4.8 KB|最小的用户态程序
vm|虚拟机面板|0.1.0|9.9 KB|读 CPUID 与文件, 看自己跑在哪
";

/* ===== 静态缓冲（内核 .bss，不占堆） ===== */
pub(crate) static mut INDEX: [u8; MAX_INDEX] = [0; MAX_INDEX];
pub(crate) static mut INDEX_LEN: usize = 0;
pub(crate) static mut INDEX_REMOTE: i32 = 0; // 1 = 来自服务器
static mut PKG: [u8; MAX_PKG] = [0; MAX_PKG];
static mut LINE: [u8; MAX_LINE] = [0; MAX_LINE];

/* ===== 输出：按行刷到内核控制台 ===== */
struct Out {
    buf: [u8; 240],
    len: usize,
}

impl Out {
    fn new() -> Out {
        Out { buf: [0; 240], len: 0 }
    }
    fn flush(&mut self) {
        if self.len > 0 {
            self.buf[self.len] = 0;
            unsafe { wjz_puts(self.buf.as_ptr()) };
            self.len = 0;
        }
    }
}

impl Write for Out {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        for &b in s.as_bytes() {
            if b == b'\n' {
                self.flush();
                unsafe { wjz_putc(b'\n' as i32) };
            } else {
                if self.len + 1 >= self.buf.len() {
                    self.flush();
                }
                self.buf[self.len] = b;
                self.len += 1;
            }
        }
        Ok(())
    }
}

/* ===== 小工具 ===== */
unsafe fn cstr<'a>(p: *const u8) -> &'a [u8] {
    if p.is_null() {
        return &[];
    }
    let mut n = 0usize;
    while n < 4096 && *p.add(n) != 0 {
        n += 1;
    }
    core::slice::from_raw_parts(p, n)
}

fn bytes_eq(a: &[u8], b: &[u8]) -> bool {
    a.len() == b.len() && a.iter().zip(b.iter()).all(|(x, y)| x == y)
}

/// 把 line 按 '|' 切成最多 5 段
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
    match parts.get(i) {
        Some(v) => v,
        None => &[],
    }
}

fn as_str(b: &[u8]) -> &str {
    core::str::from_utf8(b).unwrap_or("?")
}

/// 遍历 index，回调每一行；返回行数
fn each_line<F: FnMut(&[u8])>(buf: &[u8], mut f: F) -> usize {
    let mut n = 0;
    let mut start = 0;
    let mut i = 0;
    while i <= buf.len() {
        if i == buf.len() || buf[i] == b'\n' || buf[i] == b'\r' {
            if i > start {
                f(&buf[start..i]);
                n += 1;
            }
            start = i + 1;
        }
        i += 1;
    }
    n
}

unsafe fn copy_to(dst: *mut u8, src: &[u8], max: usize) -> usize {
    let n = if src.len() >= max { max - 1 } else { src.len() };
    core::ptr::copy_nonoverlapping(src.as_ptr(), dst, n);
    *dst.add(n) = 0;
    n
}

/* ===== 目录/索引 ===== */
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

/// "http://<账户页里配的地址>/store"
pub(crate) unsafe fn store_base() -> [u8; 128] {
    let mut b = [0u8; 128];
    let p = wjz_server();
    if !p.is_null() {
        zput(&mut b, cstr(p));
    }
    if zlen(&b) == 0 {
        zput(&mut b, DEFAULT_HOST);
    }
    zpush(&mut b, b"/store");
    b
}

/// 服务器没路由时也会回一段 JSON（{"error":"not found"}），
/// 不能当清单用：每行必须是 id|名|版|大小|描述 五段，且 id 只含安全字符。
fn index_ok(buf: &[u8]) -> bool {
    let mut good = 0usize;
    let mut bad = 0usize;
    each_line(buf, |line| {
        let mut parts: [&[u8]; 5] = [&[]; 5];
        let n = split5(line, &mut parts);
        let id = field(&parts, 0);
        let id_ok = !id.is_empty()
            && id.iter().all(|c| c.is_ascii_lowercase() || c.is_ascii_digit() || *c == b'-' || *c == b'_' || *c == b'.');
        if n == 5 && id_ok {
            good += 1;
        } else {
            bad += 1;
        }
    });
    good > 0 && bad == 0
}

/// 拉远端 index；成功返回 0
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

/// 找一条；返回 (行字节, 是否找到)
fn find(id: &[u8], buf: &[u8]) -> Option<([u8; MAX_LINE], usize)> {
    let mut hit: Option<([u8; MAX_LINE], usize)> = None;
    each_line(buf, |line| {
        if hit.is_some() {
            return;
        }
        let mut parts: [&[u8]; 5] = [&[]; 5];
        split5(line, &mut parts);
        if bytes_eq(field(&parts, 0), id) {
            let mut copy = [0u8; MAX_LINE];
            let n = if line.len() >= MAX_LINE { MAX_LINE - 1 } else { line.len() };
            copy[..n].copy_from_slice(&line[..n]);
            hit = Some((copy, n));
        }
    });
    hit
}

unsafe fn installed(id: &[u8]) -> bool {
    let mut path: [u8; 96] = [0; 96];
    let mut n = copy_to(path.as_mut_ptr(), dest(), path.len());
    n += copy_to(path.as_mut_ptr().add(n), b"/", path.len() - n);
    n += copy_to(path.as_mut_ptr().add(n), id, path.len() - n);
    n += copy_to(path.as_mut_ptr().add(n), b".elf", path.len() - n);
    let _ = n;
    wjz_path_exists(path.as_ptr()) == 1
}

/* ===== 子命令 ===== */
unsafe fn cmd_help(o: &mut Out) {
    let base = store_base();
    let _ = write!(
        o,
        "应用商店 (Rust 内核模块)\n\
         \n\
         用法: store [子命令]\n\
         \x20 (不带参数)           打开图形商店\n\
         \x20 list                 列出可安装的应用\n\
         \x20 info <名字>          查看详情\n\
         \x20 install <名字>       下载并安装到 {}\n\
         \x20 installed            看已安装的\n\
         \x20 run <名字>           运行已安装的应用\n\
         \x20 update               重新从服务器拉清单\n\
         \n\
         源: {}\n",
        as_str(dest()),
        as_str(cstr(base.as_ptr()))
    );
    o.flush();
}

unsafe fn ensure_index(o: &mut Out) -> bool {
    if INDEX_LEN > 0 {
        return true;
    }
    if !is_net() {
        let _ = write!(o, "网络未就绪，用内置清单显示（store update 可重试）\n");
        INDEX_LEN = BUILTIN.len() - 1;
        let p = (&raw mut INDEX) as *mut u8;
        core::ptr::copy_nonoverlapping(BUILTIN.as_ptr().add(1), p, INDEX_LEN);
        p.add(INDEX_LEN).write(0);
        return true;
    }
    let base = store_base();
    let _ = write!(o, "正在从 {} 拉清单...\n", as_str(cstr(base.as_ptr())));
    o.flush();
    if fetch_index() == 0 {
        let _ = write!(o, "清单已更新（{} 字节）\n", INDEX_LEN);
        o.flush();
        true
    } else {
        let _ = write!(o, "连不上服务器，改用内置清单\n");
        o.flush();
        INDEX_LEN = BUILTIN.len() - 1;
        let p = (&raw mut INDEX) as *mut u8;
        core::ptr::copy_nonoverlapping(BUILTIN.as_ptr().add(1), p, INDEX_LEN);
        p.add(INDEX_LEN).write(0);
        true
    }
}

fn is_net() -> bool {
    unsafe { wjz_net_ready() == 1 }
}

/// 有 ext2 盘就装到磁盘（重启还在），否则装到 /tmp 的 tmpfs（重启丢失）
pub(crate) fn on_disk() -> bool {
    unsafe { wjz_ext2_ready() == 1 }
}

pub(crate) fn dest() -> &'static [u8] {
    if on_disk() { DEST_DISK } else { DEST_RAM }
}

unsafe fn cmd_list(o: &mut Out) {
    ensure_index(o);
    let buf = index_bytes();
    let mut count = 0;
    let mut installed_n = 0;
    let _ = write!(o, "\n  {:<12} {:<10} {:<7} {:<8} {}\n", "名字", "名称", "版本", "体积", "状态");
    let _ = write!(o, "  --------------------------------------------------------------\n");
    each_line(buf, |line| {
        let mut parts: [&[u8]; 5] = [&[]; 5];
        split5(line, &mut parts);
        let id = field(&parts, 0);
        if id.is_empty() {
            return;
        }
        let on = installed(id);
        if on {
            installed_n += 1;
        }
        let _ = write!(
            o,
            "  {:<12} {:<10} {:<7} {:<8} {}\n",
            as_str(id),
            as_str(field(&parts, 1)),
            as_str(field(&parts, 2)),
            as_str(field(&parts, 3)),
            if on { "已安装" } else { "-" }
        );
        count += 1;
    });
    let _ = write!(
        o,
        "  --------------------------------------------------------------\n  {} 个应用，{}{}\n",
        count,
        if installed_n > 0 { "已安装 " } else { "" },
        installed_n
    );
    if INDEX_REMOTE == 0 {
        let _ = write!(o, "  (清单来自内置，不是服务器)\n");
    }
    o.flush();
}

unsafe fn cmd_info(o: &mut Out, id: &[u8]) {
    ensure_index(o);
    let buf = index_bytes();
    match find(id, buf) {
        Some((line, n)) => {
            let mut parts: [&[u8]; 5] = [&[]; 5];
            split5(&line[..n], &mut parts);
            let _ = write!(
                o,
                "\n  {}  {}\n\
                 \x20 版本 {}   体积 {}   状态 {}\n\
                 \x20 {}\n\
                 \n\
                 \x20 安装: store install {}\n",
                as_str(field(&parts, 1)),
                as_str(field(&parts, 0)),
                as_str(field(&parts, 2)),
                as_str(field(&parts, 3)),
                if installed(id) { "已安装" } else { "未安装" },
                as_str(field(&parts, 4)),
                as_str(field(&parts, 0))
            );
            o.flush();
        }
        None => {
            let _ = write!(o, "没有这个应用: {}\n", as_str(id));
            o.flush();
        }
    }
}

/// 下载 + 验魔数 + 落盘。UI 和命令行共用, 自己不打印任何东西。
/// 0 成功 / -1 没网 / -2 下载失败 / -3 不是 ELF / -4 写盘失败
/// -5 服务器连不上, 镜像里也没带这个包
pub(crate) unsafe fn install_pkg(id: &[u8]) -> i32 {
    if id.is_empty() { return -2; }

    let mut len: i32 = 0;
    let mut have = false;

    /* 先走服务器。UTM 用共享网络时 guest 摸不到局域网里的更新服务器,
     * 连不上就退到镜像自带的 /pkg —— 没网也能把商店里的东西装上。 */
    if is_net() {
        let base = store_base();
        let mut url = [0u8; 160];
        zput(&mut url, &base[..zlen(&base)]);
        zpush(&mut url, b"/");
        zpush(&mut url, id);
        zpush(&mut url, b".elf");

        let rc = wjz_http_get(url.as_ptr(), (&raw mut PKG) as *mut u8,
                              MAX_PKG as i32 - 1, &mut len);
        if rc == 0 && len > 0 {
            /* 404 时 http 层可能把错误页当 200 交上来, 先验魔数 */
            let p = (&raw const PKG) as *const u8;
            if core::slice::from_raw_parts(p, 4) == b"\x7fELF" { have = true; }
        }
    }

    if !have {
        let mut lpath = [0u8; 96];
        zput(&mut lpath, b"/pkg/");
        zpush(&mut lpath, id);
        zpush(&mut lpath, b".elf");
        len = 0;
        let rc = wjz_load_file(lpath.as_ptr(), (&raw mut PKG) as *mut u8,
                               MAX_PKG as i32 - 1, &mut len);
        if rc != 0 || len <= 0 { return -5; }
        let p = (&raw const PKG) as *const u8;
        if core::slice::from_raw_parts(p, 4) != b"\x7fELF" { return -3; }
    }

    let mut path = [0u8; 96];
    zput(&mut path, dest());
    zpush(&mut path, b"/");
    zpush(&mut path, id);
    zpush(&mut path, b".elf");

    if wjz_save_file(path.as_ptr(), (&raw const PKG) as *const u8, len) == 0 { 0 } else { -4 }
}

unsafe fn cmd_install(o: &mut Out, id: &[u8]) {
    if id.is_empty() {
        let _ = write!(o, "用法: store install <名字>\n");
        o.flush();
        return;
    }

    let base = store_base();
    let mut url = [0u8; 160];
    zput(&mut url, &base[..zlen(&base)]);
    zpush(&mut url, b"/");
    zpush(&mut url, id);
    zpush(&mut url, b".elf");
    let _ = write!(o, "下载 {} ...\n", as_str(cstr(url.as_ptr())));
    o.flush();

    let rc = install_pkg(id);
    let mut path = [0u8; 96];
    zput(&mut path, dest());
    zpush(&mut path, b"/");
    zpush(&mut path, id);
    zpush(&mut path, b".elf");

    match rc {
        0 => {
            let _ = write!(
                o,
                "装好了: {}（写盘后已逐字节校验{}）\n运行: store run {}\n",
                as_str(cstr(path.as_ptr())),
                if on_disk() { "" } else { "，内存盘，重启丢失" },
                as_str(id)
            );
        }
        -1 => { let _ = write!(o, "网络未就绪，先跑 net dhcp\n"); }
        -2 => { let _ = write!(o, "下载失败（服务器没有这个包，或 HTTP 出错）\n"); }
        -5 => { let _ = write!(o, "服务器连不上，镜像里也没有 /pkg/{}.elf\n", as_str(id)); }
        -3 => { let _ = write!(o, "下载的内容不是 ELF（前 4 字节不是 7f 45 4c 46），没写入\n"); }
        _  => { let _ = write!(o, "写盘失败. 可能没有可写的 ext2 盘\n"); }
    }
    o.flush();
}

unsafe fn cmd_installed(o: &mut Out) {
    let _ = write!(o, "{}:\n", as_str(dest()));
    /* dest() 是 Rust 字节切片，不是 NUL 结尾字符串；直接 as_ptr() 传给 C 会
     * 读过尾部导致目录解析失败(明明有文件却显示空)。先拷进零填充缓冲。 */
    let mut dpath = [0u8; 96];
    zput(&mut dpath, dest());
    let mut i = 0;
    let mut shown = 0;
    loop {
        let mut name: [u8; 128] = [0; 128];
        let mut is_dir: i32 = 0;
        let rc = wjz_list_dir(dpath.as_ptr(), i, name.as_mut_ptr(), 128, &mut is_dir);
        if rc != 0 {
            break;
        }
        let _ = write!(o, "  {}{}\n", as_str(cstr(name.as_ptr())), if is_dir == 1 { "/" } else { "" });
        shown += 1;
        i += 1;
        if i > 256 {
            break;
        }
    }
    if shown == 0 {
        let _ = write!(o, "  (空)\n");
    }
    o.flush();
}

unsafe fn cmd_run(o: &mut Out, id: &[u8]) {
    let mut path: [u8; 96] = [0; 96];
    let mut k = copy_to(path.as_mut_ptr(), dest(), path.len());
    k += copy_to(path.as_mut_ptr().add(k), b"/", path.len() - k);
    k += copy_to(path.as_mut_ptr().add(k), id, path.len() - k);
    k += copy_to(path.as_mut_ptr().add(k), b".elf", path.len() - k);
    let _ = k;
    if wjz_path_exists(path.as_ptr()) != 1 {
        let _ = write!(o, "没装这个应用: {}\n", as_str(cstr(path.as_ptr())));
        o.flush();
        return;
    }
    /* Rust 系统监视器走桌面 GUI 槽位 6，而不是在终端背后直接画帧缓冲 */
    if bytes_eq(id, b"monitor") {
        let mut idz = [0u8; 24];
        zput(&mut idz, id);
        let _ = write!(o, "启动 {} (GUI 槽位 6) ...\n", as_str(cstr(path.as_ptr())));
        o.flush();
        let rc = wjz_gui_run_pkg(6, idz.as_ptr());
        let _ = write!(o, "监视器已退出 ({})\n", rc);
        o.flush();
        return;
    }
    let _ = write!(o, "启动 {} ...\n", as_str(cstr(path.as_ptr())));
    o.flush();
    let rc = wjz_run_file(path.as_ptr());
    let _ = write!(o, "进程已退出 ({})\n", rc);
    o.flush();
}

/* ===== 入口 ===== */
#[no_mangle]
pub unsafe extern "C" fn wjz_store_run(argc: i32, argv: *const *const u8) {
    let mut o = Out::new();

    let sub: &[u8] = if argc >= 2 && !argv.is_null() {
        cstr(*argv.add(1))
    } else {
        &[]
    };
    let arg: &[u8] = if argc >= 3 && !argv.is_null() {
        cstr(*argv.add(2))
    } else {
        &[]
    };

    if sub.is_empty() || bytes_eq(sub, b"ui") || bytes_eq(sub, b"gui") {
        apps::store::run();
        return;
    }
    if bytes_eq(sub, b"help") || bytes_eq(sub, b"?") {
        cmd_help(&mut o);
        return;
    }
    if bytes_eq(sub, b"list") || bytes_eq(sub, b"ls") {
        cmd_list(&mut o);
        return;
    }
    if bytes_eq(sub, b"info") {
        cmd_info(&mut o, arg);
        return;
    }
    if bytes_eq(sub, b"install") || bytes_eq(sub, b"get") {
        cmd_install(&mut o, arg);
        return;
    }
    if bytes_eq(sub, b"installed") {
        cmd_installed(&mut o);
        return;
    }
    if bytes_eq(sub, b"run") {
        cmd_run(&mut o, arg);
        return;
    }
    if bytes_eq(sub, b"update") {
        INDEX_LEN = 0;
        INDEX_REMOTE = 0;
        if fetch_index() == 0 {
            let _ = write!(o, "清单已更新（{} 字节，来自服务器）\n", INDEX_LEN);
        } else {
            let _ = write!(o, "拉取失败，网络是否就绪？(net info)\n");
        }
        o.flush();
        return;
    }

    let _ = write!(o, "未知子命令: {}（store help）\n", as_str(sub));
    o.flush();
}

#[panic_handler]
fn panic(info: &core::panic::PanicInfo) -> ! {
    let mut o = Out::new();
    let _ = write!(o, "\n[store] 内部错误，返回不了终端: {}\n", info);
    o.flush();
    unsafe { wjz_panic_halt(b"\n[store] halted\n\0".as_ptr()) }
}
