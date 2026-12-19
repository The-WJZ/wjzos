#!/usr/bin/env python3
"""
uitest.py — 开机动画 / 设置页新 UI 的截图回归

用法:
  python uitest.py anim        开机, 每 0.5s 截一张, 自动留下"接近纯黑"的动画帧
  python uitest.py settings    设置页: 关于页连点版本 -> 彩蛋 -> 开发者页
  python uitest.py update      设置页: 账户页点「检查更新」, 验证不再退回终端
"""
import os
import shutil
import socket
import subprocess
import sys
import time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T   # Mon / ppm_to_png / wait_prompt 复用

QEMU = T.QEMU
ISO = os.path.join(BASE, "wjzos-hybrid.iso")
PORT = 4627


def start(tag):
    serial = os.path.join(BASE, tag + "-serial.log")
    if os.path.exists(serial):
        os.remove(serial)
    args = [QEMU, "-M", "q35,usb=on", "-m", "512", "-display", "none",
            "-boot", "d", "-cdrom", ISO,
            "-serial", "file:" + serial,
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-device", "usb-kbd", "-vga", "std", "-no-reboot",
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT]
    p = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
    return p, serial


def read_ppm(ppm):
    with open(ppm, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    w, h = [int(x) for x in parts[1].split()]
    return w, h, parts[3]


def sample(ppm):
    """返回 (左上角像素, 全屏平均亮度)"""
    w, h, raw = read_ppm(ppm)
    corner = tuple(raw[0:3])
    total = 0
    n = 0
    for y in range(0, h, 48):
        row = y * w * 3
        for x in range(0, w, 48):
            i = row + x * 3
            total += raw[i] + raw[i + 1] + raw[i + 2]
            n += 1
    return corner, total / max(n, 1) / 3.0


def anim_stage():
    p, serial = start("anim")
    saved = 0
    try:
        m = None
        tmp = os.path.join(BASE, "anim-tmp.ppm")
        t0 = time.time()
        while time.time() - t0 < 60:
            if m is None:
                try:
                    m = T.Mon(PORT, timeout=2)
                except OSError:
                    continue
            m.cmd("screendump " + tmp.replace("\\", "/"), wait=0.1)
            time.sleep(0.35)
            if not os.path.exists(tmp):
                continue
            try:
                corner, lum = sample(tmp)
                print("%.1fs corner=%s lum=%.1f" % (time.time() - t0, corner, lum))
                if saved < 6 and max(corner) < 40 and lum > 3:
                    dst = os.path.join(BASE, "anim-%d.ppm" % saved)
                    shutil.copyfile(tmp, dst)
                    T.ppm_to_png(dst, os.path.join(BASE, "anim-%d.png" % saved))
                    os.remove(dst)
                    saved += 1
            except Exception as e:
                print("sample 失败:", e)
            if os.path.exists(serial):
                if b"wjz@os" in open(serial, "rb").read():
                    break
        print("动画帧:", saved)
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()


def settings_stage():
    p, serial = start("ui-settings")
    try:
        if not T.wait_prompt(serial, timeout=240):
            print("没有等到 shell")
            return
        m = T.Mon(PORT)
        time.sleep(1)
        m.type("settings\n"); time.sleep(5)
        m.shot("ui-general")                 # 启动页: 不应再有「显示内核日志」

        m.key("5"); time.sleep(2)            # 关于页
        m.shot("ui-about")

        for _ in range(3):                   # 连点三次版本号
            m.key("ret"); time.sleep(0.35)
        time.sleep(1.2)
        m.shot("ui-egg")                     # 「啥都没有」弹窗

        # 光标进设置页时在屏幕中央 (512,384), 弹窗热词「没有」大约在 (304,378)
        m.cmd("mouse_move -104 -4", 0.4)
        for _ in range(3):
            m.cmd("mouse_button 1", 0.15)
            m.cmd("mouse_button 0", 0.45)
        time.sleep(0.4)
        m.shot("ui-unlocked")                # 提示「已打开开发者」

        time.sleep(1.6)
        m.key("7"); time.sleep(2)            # 开发者页
        m.shot("ui-dev")
        m.key("ret"); time.sleep(1.5)        # 打开「显示内核日志」
        m.shot("ui-dev-on")

        m.key("esc"); time.sleep(2)
        m.type("cat /etc/settings.conf\n"); time.sleep(3)
        m.shot("ui-conf")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()


def update_stage():
    p, serial = start("ui-update")
    try:
        if not T.wait_prompt(serial, timeout=240):
            print("没有等到 shell")
            return
        m = T.Mon(PORT)
        time.sleep(1)
        m.type("settings\n"); time.sleep(5)
        m.key("6"); time.sleep(2)            # 账户页
        for _ in range(3):
            m.key("down"); time.sleep(0.3)   # device_id -> reg_state -> register -> update
        m.key("ret"); time.sleep(1.0)
        m.shot("ui-update-busy")             # 等待框
        time.sleep(float(os.environ.get("UPD_WAIT", "40")))
        m.shot("ui-update-result")           # 结果弹窗
        m.key("ret"); time.sleep(1.5)
        m.shot("ui-update-back")             # 关掉弹窗回到设置页, 没有退出到终端
        m.key("esc"); time.sleep(2)
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()


if __name__ == "__main__":
    stage = sys.argv[1] if len(sys.argv) > 1 else "settings"
    {"anim": anim_stage, "settings": settings_stage, "update": update_stage}[stage]()
