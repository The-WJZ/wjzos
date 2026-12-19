#!/usr/bin/env python3
"""offline_store.py — 断网状态下商店装包 + 回终端补提示符
启动参数故意不带网卡, 模拟 iPad/UTM 里摸不到更新服务器的情况。
截图 os-*.png, 串口 os-serial.log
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
IMG = os.path.join(BASE, "os-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "os-serial.log")
PORT = 5588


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
         "-serial", "file:" + SERIAL, "-no-shutdown",
         "-drive", "file=%s,format=raw,if=virtio" % IMG,
         "-nic", "none",
         "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT],
        cwd=BASE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        if not wait_text(SERIAL, b"start_mode"):
            print("启动超时")
            return 2
        time.sleep(5)
        m = T.Mon(PORT)
        time.sleep(0.5)
        m.shot("os-01-desktop")

        m.key("1", 0.3); time.sleep(0.5)     # 桌面 -> 应用商店
        m.key("ret", 0.4); time.sleep(6.0)   # 没网, 等它退到内置清单
        m.shot("os-02-store")

        m.key("down", 0.3); time.sleep(0.4)  # Hello
        m.key("ret", 0.4); time.sleep(6.0)   # 安装(应走 /pkg)
        m.shot("os-03-install")
        m.key("ret", 0.4); time.sleep(1.2)   # 关掉弹窗
        m.shot("os-04-installed")

        m.key("esc", 0.4); time.sleep(1.5)   # 退出商店回桌面
        m.key("3", 0.3); time.sleep(0.4)     # 终端
        m.key("ret", 0.4); time.sleep(2.0)
        m.shot("os-05-terminal")
        m.type("date\n", 0.08); time.sleep(2.0)
        m.shot("os-06-date")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
        with open(SERIAL, "rb") as f:
            log = f.read().decode("utf-8", "ignore")
        print(log[-900:])


if __name__ == "__main__":
    sys.exit(main())