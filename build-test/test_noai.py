#!/usr/bin/env python3
"""test_noai.py — 验证删掉 ai 之后内核照常启动, shell 里没有 ai 命令"""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wjz_boot_test import BASE, ISO, SERIAL, MON_PORT, Monitor, wait_prompt, ppm_to_png

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
DISK = os.path.join(BASE, "testdisk.ext2")


def main():
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    args = [QEMU, "-cdrom", ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-drive", "id=disk0,file=" + DISK.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + SERIAL,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % MON_PORT, "-no-reboot",
            "-usb", "-device", "usb-kbd"]
    proc = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    ok = False
    try:
        if not wait_prompt(SERIAL):
            print("起不来")
            return 2
        ok = True
        mon = Monitor(MON_PORT)
        time.sleep(0.5)
        mon.type("help\n")
        time.sleep(3.0)
        ppm = os.path.join(BASE, "noai_help.ppm")
        mon.cmd("screendump " + ppm.replace("\\", "/"), wait=1.0)
        ppm_to_png(ppm, os.path.join(BASE, "noai_help.png"))
        mon.type("ai 静夜\n")
        time.sleep(2.0)
        mon.type("uptime\n")
        time.sleep(2.0)
        ppm2 = os.path.join(BASE, "noai_ai.ppm")
        mon.cmd("screendump " + ppm2.replace("\\", "/"), wait=1.0)
        ppm_to_png(ppm2, os.path.join(BASE, "noai_ai.png"))
        mon.cmd("quit", wait=0.2)
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()

    with open(SERIAL, "rb") as f:
        data = f.read().decode("utf-8", "replace")
    print("=== 串口尾部 ===")
    print("\n".join(data.splitlines()[-25:]))
    print("=== help 里有 ai 吗 ===", " ai " in data or "ai [提示词]" in data)
    print("起 shell:", ok)


if __name__ == "__main__":
    sys.exit(main())
