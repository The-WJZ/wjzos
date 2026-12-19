#!/usr/bin/env python3
"""tz_test.py — 检查设置里新增的「时区」项 + date 输出"""
import os
import shutil
import subprocess
import sys
import time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

VER = open(os.path.join(BASE, "version.txt"), encoding="utf-8-sig").read().strip()
IMG = os.path.join(BASE, "tz-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "tz-serial.log")
PORT = 5586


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
         "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT],
        cwd=BASE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        if not wait_text(SERIAL, b"start_mode"):
            print("启动超时")
            return 2
        time.sleep(4)
        m = T.Mon(PORT)
        time.sleep(0.4)
        m.key("2", 0.3); time.sleep(0.4)     # 桌面 -> 设置
        m.key("ret", 0.5); time.sleep(2.0)
        m.shot("tz-01-settings")
        # 往下走到启动页末尾(时区是启动页第 4 项)
        for _ in range(3):
            m.key("down", 0.25); time.sleep(0.3)
        m.shot("tz-02-utc")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()


if __name__ == "__main__":
    sys.exit(main())