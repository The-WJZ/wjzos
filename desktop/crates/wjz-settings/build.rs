//! 给 exe 塞窗口图标和版本信息。
//!
//! 只用 mingw 自带的 windres，不引入额外 crate（这台机器上 crates.io 不稳）。
//! 找不到 windres 就安静跳过，不影响编译。

use std::env;
use std::path::PathBuf;
use std::process::Command;

fn main() {
    println!("cargo:rerun-if-changed=app.rc");
    println!("cargo:rerun-if-changed=assets/AppLogo.ico");

    if env::var("CARGO_CFG_TARGET_OS").as_deref() != Ok("windows") {
        return;
    }
    if !PathBuf::from("app.rc").exists() {
        return;
    }

    let out = PathBuf::from(env::var("OUT_DIR").unwrap()).join("app_res.o");
    let mut ok = false;
    for bin in ["windres", "x86_64-w64-mingw32-windres", "windres.exe"] {
        let r = Command::new(bin)
            .args(["--codepage=65001", "-O", "coff", "-o"])
            .arg(&out)
            .arg("app.rc")
            .status();
        if let Ok(s) = r {
            if s.success() {
                ok = true;
                break;
            }
        }
    }
    if ok {
        println!("cargo:rustc-link-arg={}", out.display());
    } else {
        println!("cargo:warning=没有找到 windres，exe 将不带图标资源");
    }
}
