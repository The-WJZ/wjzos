#!/usr/bin/env python3
"""test4.py — 最终验收: 装两个包 + 运行 + 浏览器 + 重启后仍在"""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wjz_boot_test import (BASE, ISO, SERIAL, MON_PORT, Monitor,
                           ppm_to_png, wait_prompt)

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
DISK = os.path.join(BASE, "testdisk.ext2")


def shot(mon, tag):
    p = os.path.join(BASE, tag + ".ppm")
    if os.path.exists(p):
        os.remove(p)
    mon.cmd("screendump " + p.replace("\\", "/"), wait=0.8)
    time.sleep(0.8)
    if os.path.exists(p) and os.path.getsize(p) > 0:
        ppm_to_png(p, os.path.join(BASE, tag + ".png"))
        os.remove(p)
    else:
        print("截图失败:", tag)


def boot(fn):
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    args = [QEMU, "-cdrom", ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-drive", "id=disk0,file=" + DISK.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + SERIAL,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % MON_PORT, "-no-reboot"]
    proc = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        if not wait_prompt(SERIAL):
            print("起不来")
            return
        mon = Monitor(MON_PORT)
        time.sleep(0.5)
        fn(mon)
        mon.cmd("quit", wait=0.2)
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
    time.sleep(1.0)


def r1(mon):
    mon.type("pkg install hello\n")
    time.sleep(6.0)
    mon.type("pkg run hello\n")
    time.sleep(6.0)
    time.sleep(4.0)
    mon.type("browser http://example.com\n")
    time.sleep(9.0)
    shot(mon, "final_browser")
    mon.cmd("sendkey esc", 0.1)
    time.sleep(1.5)
    mon.type("uptime\n")
    time.sleep(2.0)
    shot(mon, "final_pkg")


def r2(mon):
    mon.type("pkg list\n")
    time.sleep(2.5)
    mon.type("ls /mnt/apps\n")
    time.sleep(2.5)
    mon.type("pkg run hello\n")
    time.sleep(6.0)
    shot(mon, "final_persist")


def main():
    boot(r1)
    boot(r2)
    with open(SERIAL, "rb") as f:
        print("--- 串口尾部 ---")
        print(f.read()[-1200:].decode("utf-8", "replace"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
