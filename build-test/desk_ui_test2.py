#!/usr/bin/env python3
"""
desk_ui_test2.py — 新桌面第二轮交互验证:
  Dock 悬停切换、菜单栏悬停换菜单、点空白关菜单、菜单项启动商店、
  窗口点外部/红点关闭、Dock 终端图标回命令行。
截图: v-01 .. v-10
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
IMG = os.path.join(BASE, "ui2-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "desk-ui2-serial.log")
PORT = 5578


def move(m, dx, dy):
    while abs(dx) > 200 or abs(dy) > 200:
        sx = max(-200, min(200, dx))
        sy = max(-200, min(200, dy))
        m.cmd("mouse_move %d %d" % (sx, sy), 0.25)
        dx -= sx
        dy -= sy
    if dx or dy:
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

        # 1) Dock 悬停切换: 图标0 → 图标1
        move(m, -66, 335)      # (446,719)
        move(m, 66, 0)         # (512,719)
        time.sleep(0.8)
        m.shot("v-01-dock-hover1")

        # 2) 打开「文件」菜单 → 悬停切到「显示」
        move(m, -200, -200)
        move(m, -192, -200)    # (120,319)
        move(m, 0, -200)
        move(m, 0, -105)       # (120,14)
        click(m)
        time.sleep(0.7)
        m.shot("v-02-file-menu")
        move(m, 56, 0)         # (176,14) 「显示」
        time.sleep(0.7)
        m.shot("v-03-view-menu")
        move(m, 24, 37)        # (200,51) 第一项「重新绘制桌面」
        time.sleep(0.6)
        m.shot("v-04-view-hover")
        click(m)               # 触发重新绘制桌面
        time.sleep(0.8)
        m.shot("v-05-repainted")

        # 3) 打开品牌菜单 → 打开应用商店
        move(m, -140, -37)     # (60,14)
        click(m)
        time.sleep(0.7)
        move(m, 10, 73)        # (70,87) 「打开应用商店」
        time.sleep(0.5)
        click(m)
        time.sleep(5.0)
        m.shot("v-06-store")
        m.key("esc"); time.sleep(2.5)
        m.shot("v-07-back")

        # 4) 关于本机: 点外部关闭; 再开: 点红点关闭
        move(m, 0, 0)
        # 指针在 (70,87)
        move(m, -10, -73)      # (60,14) 品牌菜单
        click(m)
        time.sleep(0.5)
        move(m, 10, 37)        # (70,51) 关于本机
        click(m)
        time.sleep(0.8)
        move(m, 500, 100)      # (570,151)? 需要点到窗口外 -> 多移到 (570,600)
        move(m, 0, 200)
        move(m, 0, 200)
        move(m, 0, 49)         # (570,600)
        # 先开一次: 确认窗口在, 再点外部
        m.shot("v-08a-about")
        move(m, 0, 0)
        # 重新流程: 此时窗口还开着, 刚才只是移动; 点外部 (150,600)
        move(m, -200, 0)
        move(m, -200, 0)
        move(m, -20, 0)        # (150,600)
        click(m)
        time.sleep(0.8)
        m.shot("v-08-about-closed")

        move(m, 0, 0)
        # 指针 (150,600) → 品牌菜单 (60,14)
        move(m, 0, -200)
        move(m, 0, -200)
        move(m, -90, -186)     # (60,14)
        click(m)
        time.sleep(0.5)
        move(m, 10, 37)        # (70,51)
        click(m)
        time.sleep(0.8)
        move(m, 244, 149)      # (314,200) 红点
        time.sleep(0.4)
        click(m)
        time.sleep(0.8)
        m.shot("v-09-reddot-closed")

        # 5) 点 Dock 终端图标 → 回命令行
        move(m, 132, 200)      # (446,400)
        move(m, 132, 200)      # (578,600)
        move(m, 0, 119)        # (578,719)
        time.sleep(0.6)
        m.shot("v-10-terminal-hover")
        click(m)
        time.sleep(2.0)
        m.shot("v-10-shell")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
        with open(SERIAL, "rb") as f:
            log = f.read().decode("utf-8", "ignore")
        print(log[log.rfind("start_mode"):][-600:])


if __name__ == "__main__":
    sys.exit(main())