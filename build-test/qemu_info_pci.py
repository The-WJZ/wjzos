#!/usr/bin/env python3
"""qemu_info_pci.py — 不走内核, 直接问 QEMU 的 monitor: info pci / info usb"""
import os
import socket
import subprocess
import sys
import time

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
PORT = 5566


def main():
    args = [QEMU, "-m", "1G", "-display", "none", "-vga", "std",
            "-usb", "-device", "usb-kbd",
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT, "-no-reboot"]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(3)
    try:
        s = socket.create_connection(("127.0.0.1", PORT), 3)
        time.sleep(0.5)
        s.recv(65536)
        out = b""
        for cmd in (b"info pci\n", b"info usb\n", b"quit\n"):
            s.sendall(cmd)
            time.sleep(1.0)
            s.setblocking(False)
            try:
                while True:
                    d = s.recv(65536)
                    if not d:
                        break
                    out += d
            except (BlockingIOError, OSError):
                pass
            s.setblocking(True)
        print(out.decode("utf-8", "replace"))
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
