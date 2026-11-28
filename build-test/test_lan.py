#!/usr/bin/env python3
"""test_lan.py — 用局域网地址(192.168.x.x)注册, 验证同一网络能上报"""
import os, sys, time, shutil
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

DISK = os.path.join(T.BASE, "testdisk.ext2")
RUN = os.path.join(T.BASE, "lan_disk.ext2")


def main():
    shutil.copyfile(DISK, RUN)
    ser = os.path.join(T.BASE, "lan-serial.log")
    if os.path.exists(ser):
        os.remove(ser)
    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-drive", "id=disk0,file=" + RUN.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + ser,
            "-monitor", "tcp:127.0.0.1:5598,server,nowait", "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    try:
        if not T.wait_prompt(ser):
            print("没起来"); return 2
        m = T.Mon(5598)
        time.sleep(1)

        m.type("account\n"); time.sleep(2)
        m.shot("lan-endpoint")

        m.type("register\n"); time.sleep(1.5)
        m.type("lan-user\n"); time.sleep(1)
        m.type("lan.user.example.com\n"); time.sleep(1)
        m.type("y\n"); time.sleep(10)
        m.shot("lan-register")

        m.type("update\n"); time.sleep(10)
        m.shot("lan-update")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
