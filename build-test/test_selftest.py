#!/usr/bin/env python3
"""test_selftest.py — 开机自检输出 + start_mode 提示"""
import os, sys, time
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

SER = os.path.join(T.BASE, "selftest-serial.log")


def main():
    if os.path.exists(SER):
        os.remove(SER)
    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-serial", "file:" + SER,
            "-monitor", "tcp:127.0.0.1:5575,server,nowait", "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    try:
        if not T.wait_prompt(SER):
            print("没起来")
            return 2
        m = T.Mon(5575)
        time.sleep(2)
        m.shot("selftest-boot")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()
    print(open(SER, "rb").read().decode("utf-8", "replace"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
