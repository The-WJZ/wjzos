#!/usr/bin/env python3
"""test_account.py — 设备ID/开机计数 → register 真上报 → update 拉清单"""
import os, sys, time, shutil
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

DISK = os.path.join(T.BASE, "testdisk.ext2")
RUN = os.path.join(T.BASE, "acct_disk.ext2")


def main():
    shutil.copyfile(DISK, RUN)
    ser = os.path.join(T.BASE, "acc-serial.log")
    if os.path.exists(ser):
        os.remove(ser)

    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-drive", "id=disk0,file=" + RUN.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + ser,
            "-monitor", "tcp:127.0.0.1:5596,server,nowait", "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    try:
        if not T.wait_prompt(ser):
            print("没起来"); return 2
        m = T.Mon(5596)
        time.sleep(1)

        m.type("account\n"); time.sleep(2)
        m.shot("acc-info")

        m.type("register\n"); time.sleep(1.5)
        m.type("wjz-tester\n"); time.sleep(1)
        m.type("wjz@example.com\n"); time.sleep(1)
        m.type("y\n"); time.sleep(8)
        m.shot("acc-register")

        m.type("update\n"); time.sleep(8)
        m.shot("acc-update")

        m.type("cat /mnt/account.conf\n"); time.sleep(2.5)
        m.shot("acc-conf")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
