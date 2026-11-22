#!/usr/bin/env python3
"""test_browser.py — 只测浏览器: 打开 / 输入 / 滚动 / 退出, 每步截图"""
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


def key(mon, k, n=1, gap=0.05):
    for _ in range(n):
        mon.cmd("sendkey " + k, gap)


def main():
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
            return 2
        mon = Monitor(MON_PORT)
        time.sleep(0.5)

        mon.type("browser\n")
        time.sleep(4.0)
        shot(mon, "b_start")

        # 起始页里敲几个字, 看地址栏是否有反应
        mon.type("example.com\n")
        time.sleep(8.0)
        shot(mon, "b_typed")

        # ESC 应该退回 shell
        key(mon, "esc")
        time.sleep(2.5)
        shot(mon, "b_esc")
        mon.type("uptime\n")
        time.sleep(2.0)
        shot(mon, "b_alive")

        # 直接带 URL 打开 + 滚动 + ESC
        mon.type("browser http://example.com\n")
        time.sleep(8.0)
        key(mon, "pgdn", 3, 0.15)
        time.sleep(1.0)
        shot(mon, "b_scroll")
        key(mon, "esc")
        time.sleep(1.5)
        shot(mon, "b_exit2")

        mon.cmd("quit", wait=0.2)
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()

    with open(SERIAL, "rb") as f:
        print("--- 串口尾部 ---")
        print(f.read()[-1200:].decode("utf-8", "replace"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
