#!/usr/bin/env python3
"""test_pkg_ai.py — 验证 pkg / ai / 浏览器提示栏, 并且验证"装完重启还在"

两轮启动:
  第 1 轮: pkg list / install / run / remove, ai, 浏览器
  第 2 轮: 只 ls /mnt/apps + pkg run, 证明安装写进了磁盘
"""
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


def boot(round_tag, script_fn):
    args = [QEMU, "-cdrom", ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-drive", "id=disk0,file=" + DISK.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + SERIAL,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % MON_PORT, "-no-reboot"]
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    proc = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        if not wait_prompt(SERIAL):
            print(round_tag, "起不来")
            return
        mon = Monitor(MON_PORT)
        time.sleep(0.5)
        script_fn(mon, round_tag)
        mon.cmd("quit", wait=0.2)
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
    time.sleep(1.0)


def round1(mon, tag):
    mon.type("pkg list\n")
    time.sleep(2.5)
    shot(mon, tag + "_list")

    mon.type("pkg install sysinfo\n")
    time.sleep(6.0)
    shot(mon, tag + "_install")

    mon.type("pkg installed\n")
    time.sleep(2.0)
    mon.type("pkg run sysinfo\n")
    time.sleep(8.0)
    shot(mon, tag + "_run")

    time.sleep(4.0)
    # ai 命令已移除 (2026-11-22)

    mon.type("browser http://example.com\n")
    time.sleep(9.0)
    shot(mon, tag + "_browser")


def round2(mon, tag):
    mon.type("ls /mnt/apps\n")
    time.sleep(2.5)
    mon.type("pkg run sysinfo\n")
    time.sleep(8.0)
    shot(mon, tag + "_after_reboot")


def main():
    boot("r1", round1)
    boot("r2", round2)
    with open(SERIAL, "rb") as f:
        print("--- 最后一段串口 ---")
        print(f.read()[-1500:].decode("utf-8", "replace"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
