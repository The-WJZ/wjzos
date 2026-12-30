//! userapps —— WJZOS 用户态 GUI 应用（files / notes / calc / store）
//!
//! 每个应用编译成独立 ELF 进程运行，通过 C 端 wjz_gui_client.c 提供的
//! 显示列表 / 事件 / VFS / HTTP 等 syscall 封装与内核合成服务交互。
#![no_std]
#![allow(dead_code, unused_imports, unused_macros, unused_unsafe, static_mut_refs, unreachable_patterns, unused_variables, unused_assignments, non_upper_case_globals, improper_ctypes)]

#[path = "../../WJZKernel/ruststore/src/ffi.rs"]
pub mod ffi;
#[path = "../../WJZKernel/ruststore/src/ui.rs"]
pub mod ui;
pub mod apps;
pub(crate) mod store_core;
pub(crate) use store_core::*;

use core::panic::PanicInfo;

#[panic_handler]
fn panic(_info: &PanicInfo) -> ! {
    unsafe { crate::ffi::wjz_panic_halt(b"wjzapps panic\0".as_ptr()); }
    loop {}
}

extern "C" {
    fn wjz_user_exit(code: i32) -> !;
    fn wjz_user_now_ms() -> i32;
    fn wjz_user_note_open(path: *const u8);
    fn wjz_user_take_note(buf: *mut u8, cap: i32) -> i32;
}

use crate::ffi::*;

pub(crate) unsafe fn clock() -> ui::Clock { ui::read_clock() }

#[no_mangle]
pub unsafe extern "C" fn wjz_app_files_main() -> ! {
    ui::SW = 1024; ui::SH = 768;
    let g = ui::geo(ui::SW, ui::SH);
    let mut app = apps::files::FilesApp::new();
    app.ensure_started();
    let mut last_buttons = 0i32;
    app.paint(&g, &clock());
    loop {
        let (mut ty, mut key, mut ch, mut x, mut y, mut buttons, mut wheel) =
            (0i32, 0u32, 0i32, 0i32, 0i32, 0i32, 0i32);
        if wjz_ui_read(&mut ty, &mut key, &mut ch, &mut x, &mut y, &mut buttons, &mut wheel) != 0 { break; }
        if ty == 0 {
            if ch == 27 { break; }
            let mut note_path = [0u8; 128];
            if app.key(ch, &mut note_path) {
                wjz_user_note_open(note_path.as_ptr());
            } else if ch == 13 || ch == 10 || ch == 32 {
                /* key() 已经在 Enter 时尝试打开；若返回 false 可能是目录切换，已刷新 */
            }
        } else if wheel != 0 {
            app.wheel(wheel);
        } else if (buttons & 1) != 0 && (last_buttons & 1) == 0 {
            let mut note_path = [0u8; 128];
            if app.click(&g, x, y, &mut note_path) {
                wjz_user_note_open(note_path.as_ptr());
            }
        }
        last_buttons = buttons;
        app.paint(&g, &clock());
    }
    wjz_user_exit(0);
}

#[no_mangle]
pub unsafe extern "C" fn wjz_app_notes_main() -> ! {
    ui::SW = 1024; ui::SH = 768;
    let g = ui::geo(ui::SW, ui::SH);
    let mut app = apps::notes::NotesApp::new();
    app.init();
    let mut last_buttons = 0i32;
    app.paint(&g, &clock());
    loop {
        let (mut ty, mut key, mut ch, mut x, mut y, mut buttons, mut wheel) =
            (0i32, 0u32, 0i32, 0i32, 0i32, 0i32, 0i32);
        let mut ctext = [0u8; 64];
        let mut ctlen = 0i32;
        if wjz_ui_read_ex(&mut ty, &mut key, &mut ch, &mut x, &mut y,
                          &mut buttons, &mut wheel, ctext.as_mut_ptr(), &mut ctlen) != 0 { break; }
        if ty == 3 {
            /* EV_COMMIT：虚拟键盘投递的整串 UTF-8（或控制码） */
            app.commit_text(ctext.as_ptr(), ctlen, ch);
        } else if ty == 0 {
            if ch == 27 { break; }
            if ch == 19 { app.save(); }
            else if ch == 20 {
                let mut pb = [0u8; 128];
                if wjz_user_take_note(pb.as_mut_ptr(), pb.len() as i32) > 0 {
                    /* open_external 期望以 0 结尾 */
                    app.open_external(pb.as_ptr());
                }
            } else { app.key(ch); }
        } else if (buttons & 1) != 0 && (last_buttons & 1) == 0 {
            /* 顶栏按钮由桌面壳处理；内容区暂无点击动作 */
        }
        last_buttons = buttons;
        app.paint(&g, &clock());
    }
    wjz_user_exit(0);
}

#[no_mangle]
pub unsafe extern "C" fn wjz_app_calc_main() -> ! {
    ui::SW = 1024; ui::SH = 768;
    let g = ui::geo(ui::SW, ui::SH);
    let mut app = apps::calc::CalcApp::new();
    let mut last_buttons = 0i32;
    app.paint(&g, &clock());
    loop {
        let (mut ty, mut key, mut ch, mut x, mut y, mut buttons, mut wheel) =
            (0i32, 0u32, 0i32, 0i32, 0i32, 0i32, 0i32);
        if wjz_ui_read(&mut ty, &mut key, &mut ch, &mut x, &mut y, &mut buttons, &mut wheel) != 0 { break; }
        if ty == 0 {
            if ch == 27 { break; }
            if ch > 0 && ch < 256 { app.press(ch as u8); }
        } else if (buttons & 1) != 0 && (last_buttons & 1) == 0 {
            app.click(&g, x, y);
        }
        last_buttons = buttons;
        app.paint(&g, &clock());
    }
    wjz_user_exit(0);
}

#[no_mangle]
pub unsafe extern "C" fn wjz_app_store_main() -> ! {
    ui::SW = 1024; ui::SH = 768;
    apps::store::run();
    wjz_user_exit(0);
}

#[no_mangle]
pub unsafe extern "C" fn wjz_app_monitor_main() -> ! {
    ui::SW = 1024; ui::SH = 768;
    let g = ui::geo(ui::SW, ui::SH);
    let mut app = apps::monitor::MonitorApp::new();
    let mut last_buttons = 0i32;
    app.refresh();
    app.paint(&g, &clock());
    loop {
        let (mut ty, mut key, mut ch, mut x, mut y, mut buttons, mut wheel) =
            (0i32, 0u32, 0i32, 0i32, 0i32, 0i32, 0i32);
        if wjz_ui_read(&mut ty, &mut key, &mut ch, &mut x, &mut y, &mut buttons, &mut wheel) != 0 { break; }
        if ty == 0 {
            if ch == 27 { break; }
        }
        last_buttons = buttons;
        app.refresh();
        app.paint(&g, &clock());
    }
    wjz_user_exit(0);
}