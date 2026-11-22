#!/usr/bin/env python3
"""test_usbmouse.py — 挂 usb-mouse, 看内核能不能收到 HID 鼠标报告"""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wjz_boot_test import BASE, ISO, SERIAL, MON_PORT, Monitor, wait_prompt

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
DISK = os.path.join(BASE, "testdisk.ext2")


def main():
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    args = [QEMU, "-cdrom", ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-usb", "-device", "usb-kbd", "-device", "usb-mouse",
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
        mon.cmd("mouse_move 20 10", wait=0.3)
        time.sleep(0.5)
        mon.cmd("mouse_move -20 -10", wait=0.3)
        time.sleep(0.5)
        mon.type("help\n")
        time.sleep(2.0)
        mon.cmd("quit", wait=0.2)
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()

    with open(SERIAL, "rb") as f:
        data = f.read().decode("utf-8", "replace")
    print("--- usb 相关 ---")
    for line in data.splitlines():
        if "usb" in line.lower() or "WJZOS" in line:
            print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
