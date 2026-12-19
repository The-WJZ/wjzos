#!/usr/bin/env python3
"""
sweep_test.py — 第二轮: 从桌面按数字 3 进终端, 跑一批命令
覆盖: pkg(list/install/run)、net ping、blk、mount、ptr、version、date
截图 sw-*.png，串口 sw-serial.log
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
IMG = os.path.join(BASE, "sw-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "sw-serial.log")
PORT = 5582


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

        m.key("3", 0.3); time.sleep(0.4)     # 数字直选「终端」
        m.key("ret", 0.4); time.sleep(2.5)   # 回车 → 命令行
        m.shot("sw-01-shell")

        for cmd, wait in [
            ("pkg list\n", 3.0),
            ("net ping 10.0.2.2\n", 10.0),
        ]:
            m.type(cmd, 0.08)
            time.sleep(wait)
        m.shot("sw-02-pkg-ping")

        for cmd, wait in [
            ("pkg install hello\n", 5.0),
            ("pkg run hello\n", 5.0),
            ("blk\n", 2.0),
            ("mount\n", 2.0),
            ("ptr\n", 2.0),
            ("version\n", 2.0),
            ("date\n", 2.0),
        ]:
            m.type(cmd, 0.08)
            time.sleep(wait)
        m.shot("sw-03-cmds")
        m.shot("sw-04-cmds2")

        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
        with open(SERIAL, "rb") as f:
            log = f.read().decode("utf-8", "ignore")
        print(log[-1500:])


if __name__ == "__main__":
    sys.exit(main())