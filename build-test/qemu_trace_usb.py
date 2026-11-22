#!/usr/bin/env python3
"""qemu_trace_usb.py — 用 QEMU 自带 trace 看 UHCI 到底做了什么"""
import os
import subprocess
import sys
import time

BASE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO = os.path.join(BASE, "wjzos-initrd.iso")
DISK = os.path.join(BASE, "testdisk.ext2")
OUT = os.path.join(BASE, "uhci-trace.log")


def main():
    if os.path.exists(OUT):
        os.remove(OUT)
    args = [QEMU, "-cdrom", ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-usb", "-device", "usb-kbd",
            "-trace", "enable=usb_uhci*",
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-drive", "id=disk0,file=" + DISK.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + os.path.join(BASE, "trace-serial.log"),
            "-no-reboot"]
    with open(OUT, "wb") as f:
        proc = subprocess.Popen(args, cwd=BASE, stdout=f, stderr=subprocess.STDOUT)
        time.sleep(45)
        proc.kill()
        proc.wait()
    with open(OUT, "rb") as f:
        txt = f.read().decode("utf-8", "replace")
    print("trace 行数:", len(txt.splitlines()))
    for line in txt.splitlines()[:120]:
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
