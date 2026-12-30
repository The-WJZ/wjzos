//! ffi.rs —— 内核 C 胶水层（store.c / desktop.c）暴露给 Rust 的唯一接口集合。
//!
//! 所有 UI 模块与桌面壳只通过这里调用内核，不直接写 framebuffer、不碰内核内部结构。

extern "C" {
    /* 屏幕与绘制 */
    pub fn wjz_ui_size(w: *mut i32, h: *mut i32);
    pub fn wjz_ui_fill(x: i32, y: i32, w: i32, h: i32, rgb: u32);
    pub fn wjz_ui_blend(x: i32, y: i32, w: i32, h: i32, rgb: u32, alpha: i32);
    pub fn wjz_ui_text(x: i32, y: i32, s: *const u8, scale: i32, fg: u32, bg: u32);
    pub fn wjz_ui_text_tr(x: i32, y: i32, s: *const u8, scale: i32, fg: u32);
    pub fn wjz_ui_text_w(s: *const u8, scale: i32) -> i32;
    pub fn wjz_ui_dim(x: i32, y: i32, w: i32, h: i32, num: i32, den: i32);
    pub fn wjz_ui_cursor(mode: i32, x: i32, y: i32);

    /* 会话与快照 */
    pub fn wjz_ui_enter();
    pub fn wjz_ui_leave();
    pub fn wjz_ui_bg_save() -> i32;
    pub fn wjz_ui_bg_restore();
    pub fn wjz_ui_bg_restore_rect(x: i32, y: i32, w: i32, h: i32);
    pub fn wjz_ui_home_save() -> i32;
    pub fn wjz_ui_home_restore() -> i32;

    /* 输入 */
    pub fn wjz_ui_read(t: *mut i32, key: *mut u32, ch: *mut i32,
                       x: *mut i32, y: *mut i32,
                       buttons: *mut i32, wheel: *mut i32) -> i32;
    pub fn wjz_ui_poll(timeout_ms: i32, t: *mut i32, key: *mut u32, ch: *mut i32,
                       x: *mut i32, y: *mut i32,
                       buttons: *mut i32, wheel: *mut i32) -> i32;
    pub fn wjz_ui_read_ex(t: *mut i32, key: *mut u32, ch: *mut i32,
                          x: *mut i32, y: *mut i32,
                          buttons: *mut i32, wheel: *mut i32,
                          text: *mut u8, tlen: *mut i32) -> i32;
    pub fn wjz_ui_poll_ex(timeout_ms: i32, t: *mut i32, key: *mut u32, ch: *mut i32,
                          x: *mut i32, y: *mut i32,
                          buttons: *mut i32, wheel: *mut i32,
                          text: *mut u8, tlen: *mut i32) -> i32;

    /* 时间与系统 */
    pub fn wjz_ui_now_ms() -> i32;
    pub fn wjz_desk_time(y: *mut i32, mo: *mut i32, d: *mut i32, wd: *mut i32,
                         hh: *mut i32, mm: *mut i32, tz: *mut i32) -> i32;
    pub fn wjz_desk_version() -> *const u8;
    pub fn wjz_desk_user() -> *const u8;

    /* 文件与存储 */
    pub fn wjz_ui_vfs_listdir(path: *const u8, idx: i32, name: *mut u8, max: i32, is_dir: *mut i32) -> i32;
        pub fn wjz_load_file(path: *const u8, buf: *mut u8, cap: i32, out_len: *mut i32) -> i32;
    pub fn wjz_save_file(path: *const u8, data: *const u8, len: i32) -> i32;
    pub fn wjz_ext2_ready() -> i32;
    pub fn wjz_list_dir(dir: *const u8, idx: i32, name: *mut u8, max: i32, is_dir: *mut i32) -> i32;
    pub fn wjz_path_exists(path: *const u8) -> i32;
    pub fn wjz_run_file(path: *const u8) -> i32;

    /* 网络 / 应用商店 */
    pub fn wjz_net_ready() -> i32;
    pub fn wjz_http_get(url: *const u8, out: *mut u8, cap: i32, out_len: *mut i32) -> i32;
    pub fn wjz_server() -> *const u8;
    pub fn wjz_user_gui_request(app: i32) -> i32;
    pub fn wjz_puts(s: *const u8);
    pub fn wjz_putc(c: i32);

    /* 桌面胶水 */
    pub fn wjz_desk_launch(app: i32);
    pub fn wjz_desk_power(action: i32) -> i32;
    pub fn wjz_ui_dbg(code: i32);
    pub fn wjz_panic_halt(msg: *const u8) -> !;

    /* 系统监视器：只读统计快照（syscall 48）；独立 GUI 包启动（syscall 49） */
    pub fn wjz_mon_info(buf: *mut u8, cap: i32) -> i32;
    pub fn wjz_gui_run_pkg(app: i32, id: *const u8) -> i32;
}