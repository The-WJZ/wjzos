#!/usr/bin/env python3
"""test_usb.py — QEMU 里挂 usb-kbd, 看 UHCI 能不能枚举并真的收到报告"""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wjz_boot_test import (BASE, ISO, SERIAL, MON_PORT, Monitor,
                           ppm_to_png, wait_prompt)

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
DISK = os.path.join(BASE, "testdisk.ext2")


def main():
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    args = [QEMU, "-cdrom", ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-usb", "-device", "usb-kbd",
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
        mon.type("uptime\n")
        time.sleep(2.5)
        mon.type("ls /bin\n")
        time.sleep(2.5)
        p = os.path.join(BASE, "usb.ppm")
        if os.path.exists(p):
            os.remove(p)
        mon.cmd("screendump " + p.replace("\\", "/"), wait=0.8)
        time.sleep(0.8)
        if os.path.exists(p):
            ppm_to_png(p, os.path.join(BASE, "usb.png"))
            os.remove(p)
        mon.cmd("quit", wait=0.2)
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()

    with open(SERIAL, "rb") as f:
        data = f.read().decode("utf-8", "replace")
    print("--- usb 相关日志 ---")
    for line in data.splitlines():
        if "usb" in line.lower():
            print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
