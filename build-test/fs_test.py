#!/usr/bin/env python3
"""fs_test.py — 第三轮: 文件系统 / 账户 / 商店命令行 / 更新检查"""
import os
import shutil
import subprocess
import sys
import time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

VER = open(os.path.join(BASE, "version.txt"), encoding="utf-8-sig").read().strip()
IMG = os.path.join(BASE, "fs-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "fs-serial.log")
PORT = 5584


def wait_text(path, needle, timeout=180):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if os.path.exists(path):
            with open(path, "rb") as f:
                if needle in f.read():
                    return True
        time.sleep(0.3)
    return False


def main():
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    p = subprocess.Popen(
        [T.QEMU, "-M", "q35,usb=on", "-m", "512", "-display", "none",
         "-serial", "file:" + SERIAL,
         "-no-shutdown", "-drive", "file=%s,format=raw,if=virtio" % IMG,
         "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
         "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT],
        cwd=BASE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        if not wait_text(SERIAL, b"start_mode"):
            print("启动超时")
            return 2
        time.sleep(4)
        m = T.Mon(PORT)
        time.sleep(0.4)
        m.key("3", 0.3); m.key("ret", 0.4); time.sleep(2.5)

        for cmd, wait in [
            ("ls /\n", 2.0),
            ("ls /pkg\n", 2.0),
            ("account\n", 2.5),
            ("store list\n", 3.0),
            ("update\n", 8.0),
        ]:
            m.type(cmd, 0.08)
            time.sleep(wait)
        m.shot("fs-01-fs")
        m.shot("fs-02-update")

        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
        with open(SERIAL, "rb") as f:
            log = f.read().decode("utf-8", "ignore")
        print(log[-1300:])


if __name__ == "__main__":
    sys.exit(main())