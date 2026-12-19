#!/usr/bin/env python3
"""
desk_ui_test.py — 用 QEMU 鼠标/键盘走一遍新 macOS 风格桌面:
  Dock 悬停放大 + 气泡、点 Dock 进商店回桌面、菜单栏下拉、关于本机窗口、
  桌面图标悬停/点击、数字键选择、帮助菜单 → 键盘快捷键窗口。
截图: ui-01-home .. ui-14-keys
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
IMG = os.path.join(BASE, "ui-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "desk-ui-serial.log")
PORT = 5576


def move(m, dx, dy):
    """大位移分几步发, 避免超出单次相对位移范围"""
    while abs(dx) > 200 or abs(dy) > 200:
        sx = max(-200, min(200, dx))
        sy = max(-200, min(200, dy))
        m.cmd("mouse_move %d %d" % (sx, sy), 0.25)
        dx -= sx
        dy -= sy
    m.cmd("mouse_move %d %d" % (dx, dy), 0.35)


def click(m):
    m.cmd("mouse_button 1", 0.3)
    m.cmd("mouse_button 0", 0.3)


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
        m.shot("ui-01-home")                       # 指针在 (512,384)

        # 1) 悬停 Dock 的「应用商店」
        move(m, -66, 335)                          # → (446,719)
        time.sleep(0.8)
        m.shot("ui-02-dock-hover")
        click(m)
        time.sleep(5.0)
        m.shot("ui-03-store")
        m.key("esc"); time.sleep(2.5)
        m.shot("ui-04-back")

        # 2) 点菜单栏品牌菜单 → 关于本机
        # 指针回到 (446,719)
        move(m, -200, -400)                        # → (246,319)
        move(m, -186, -305)                        # → (60,14)
        click(m)
        time.sleep(0.8)
        m.shot("ui-05-menu-open")
        move(m, 10, 37)                            # → (70,51) 「关于本机」
        time.sleep(0.6)
        m.shot("ui-06-menu-hover")
        click(m)
        time.sleep(0.8)
        m.shot("ui-07-about")
        m.key("esc"); time.sleep(0.8)
        m.shot("ui-08-after-about")

        # 3) 悬停桌面右侧「应用商店」图标并点击
        move(m, 400, 10)                           # → (470,61)
        move(m, 482, 20)                           # → (952,81)
        time.sleep(0.8)
        m.shot("ui-09-desk-hover")
        click(m)
        time.sleep(5.0)
        m.shot("ui-10-store2")
        m.key("esc"); time.sleep(2.5)

        # 4) 数字键 2 → 选中「设置」→ Enter 打开
        m.key("2"); time.sleep(0.8)
        m.shot("ui-11-sel-settings")
        m.key("ret"); time.sleep(3.0)
        m.shot("ui-12-settings")
        m.key("esc"); time.sleep(2.5)

        # 5) 帮助菜单 → 键盘快捷键
        move(m, -200, -40)                         # → (752,41)
        move(m, -200, -27)                         # → (552,14)
        move(m, -200, 0)                           # → (352,14)
        move(m, -120, 0)                           # → (232,14)
        click(m)
        time.sleep(0.8)
        m.shot("ui-13-help-menu")
        m.key("down"); time.sleep(0.5)
        m.key("ret"); time.sleep(0.8)
        m.shot("ui-14-keys")
        m.key("esc"); time.sleep(0.8)
        m.shot("ui-15-end")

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