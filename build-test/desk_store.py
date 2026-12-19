#!/usr/bin/env python3
"""
desk_store.py — 从桌面进商店，用鼠标点第一行的「安装」，再关掉弹窗退回桌面。
验证 0.1.12 商店改成"只在状态变化时重画"之后, 列表/弹窗/安装流程仍然正常。
截图: ds-01-list / ds-02-install / ds-03-after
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
IMG = os.path.join(BASE, "ds-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "desk-store-serial.log")
PORT = 5572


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

        m.key("ret", 0.4)                  # 默认选中「应用商店」
        time.sleep(6.0)
        m.shot("ds-01-list")

        m.cmd("mouse_move 425 -214", 0.6)  # 中心 → 第一行「安装」按钮
        time.sleep(1.2)
        m.cmd("mouse_button 1", 0.4)
        m.cmd("mouse_button 0", 0.4)
        time.sleep(7.0)                    # 下载 + 写盘
        m.shot("ds-02-install")

        m.key("esc"); time.sleep(1.5)      # 关弹窗
        m.shot("ds-03-after")
        m.key("esc"); time.sleep(2.0)      # 退商店回桌面
        m.shot("ds-04-back")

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