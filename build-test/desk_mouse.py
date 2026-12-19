#!/usr/bin/env python3
"""
desk_mouse.py — 用 QEMU 的 PS/2 鼠标走一遍桌面: 悬停放大+气泡、点击 Dock 进商店、Esc 回桌面。
走的是和 UTM 触摸同一套「局部重绘」路径 (只差绝对坐标那一段), 用来确认
触摸时不会再整屏刷。
截图: mouse-01-home / 02-hover / 03-store / 04-back
"""
import os
import shutil
import subprocess
import sys
import time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

VER = open(os.path.join(BASE, "version.txt"), encoding="utf-8-sig").read().strip()
IMG = os.path.join(BASE, "dm-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "desk-mouse-serial.log")
PORT = 5570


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
        t0 = time.time()
        while time.time() - t0 < 120:
            if os.path.exists(SERIAL) and b"start_mode" in open(SERIAL, "rb").read():
                break
            time.sleep(0.3)
        time.sleep(4)
        m = T.Mon(PORT)
        time.sleep(0.4)
        m.shot("mouse-01-home")

        m.cmd("mouse_move -66 335", 0.6)      # 中心 (512,384) → Dock「应用商店」图标 (446,719)
        time.sleep(0.8)
        m.shot("mouse-02-hover")

        m.cmd("mouse_button 1", 0.4)
        m.cmd("mouse_button 0", 0.4)
        time.sleep(5.0)
        m.shot("mouse-03-store")

        m.key("esc"); time.sleep(2.5)
        m.shot("mouse-04-back")

        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
        with open(SERIAL, "rb") as f:
            log = f.read().decode("utf-8", "ignore")
        print(log[log.rfind("start_mode"):][-500:])


if __name__ == "__main__":
    sys.exit(main())