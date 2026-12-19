#!/usr/bin/env python3
"""test_ehci.py — q35 + EHCI 下键盘/触控是否能用 (复现 UTM 的机型)"""
import os, sys, time
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

PORT = 5610
SER = os.path.join(T.BASE, "ehci-serial.log")


def main():
    if os.path.exists(SER):
        os.remove(SER)
    args = [T.QEMU, "-M", "q35,usb=on", "-device", "usb-kbd", "-device", "usb-tablet",
            "-cdrom", T.ISO, "-m", "512", "-display", "none", "-vga", "std",
            "-serial", "file:" + SER,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT, "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=open(os.path.join(T.BASE, "ehci-qemu.err"), "wb"))
    try:
        if not T.wait_prompt(SER):
            print("没起来"); return 2
        m = T.Mon(PORT)
        time.sleep(1.5)
        m.shot("ehci-boot")
        # 键盘: 打 help 回车
        for ch in "help":
            m.key(ch)
        m.key("\n")
        time.sleep(2)
        m.shot("ehci-help")
        # 打字: echo 能不能输入
        for ch in "account":
            m.key(ch)
        m.key("\n")
        time.sleep(2)
        m.shot("ehci-account")
        # 触控: 移动鼠标指针 (usb-tablet 绝对坐标)
        m.cmd("mouse_move 200 -150", 0.5)
        m.cmd("mouse_move 100 80", 0.5)
        time.sleep(1)
        m.shot("ehci-touch")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
