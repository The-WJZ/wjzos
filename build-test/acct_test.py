#!/usr/bin/env python3
"""acct_test.py — 设置页「账户 → 检查更新」成功路径 + 改时区后 date 是否跟着变"""
import os
import shutil
import subprocess
import sys
import time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

VER = open(os.path.join(BASE, "version.txt"), encoding="utf-8-sig").read().strip()
IMG = os.path.join(BASE, "acct-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "acct-serial.log")
PORT = 5590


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
         "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
         "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT],
        cwd=BASE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        if not wait_text(SERIAL, b"start_mode"):
            print("启动超时")
            return 2
        time.sleep(5)
        m = T.Mon(PORT)
        time.sleep(0.5)

        m.key("2", 0.3); time.sleep(0.4)      # 桌面 -> 设置
        m.key("ret", 0.5); time.sleep(2.5)
        m.key("6", 0.3); time.sleep(1.0)      # 账户页
        m.shot("acct-01-page")
        m.key("down", 0.3); time.sleep(0.3)
        m.key("down", 0.3); time.sleep(0.3)
        m.key("down", 0.3); time.sleep(0.3)   # 检查更新
        m.key("ret", 0.4); time.sleep(6.0)    # 联网检查
        m.shot("acct-02-update")
        m.key("ret", 0.4); time.sleep(1.2)    # 关掉结果弹窗

        # 改时区: 回启动页, 选第 4 项「时区」, 左箭头 UTC+8 -> UTC+4
        m.key("1", 0.3); time.sleep(1.0)
        for _ in range(3):
            m.key("down", 0.3); time.sleep(0.25)
        m.key("left", 0.3); time.sleep(0.8)
        m.shot("acct-03-tz")

        m.key("esc", 0.4); time.sleep(2.0)    # 退出设置 -> 桌面
        m.shot("acct-04-back")
        m.key("3", 0.3); time.sleep(0.4)      # 终端
        m.key("ret", 0.4); time.sleep(2.0)
        m.type("date\n", 0.08); time.sleep(2.0)
        m.shot("acct-05-date")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
        with open(SERIAL, "rb") as f:
            log = f.read().decode("utf-8", "ignore")
        print(log[-700:])


if __name__ == "__main__":
    sys.exit(main())