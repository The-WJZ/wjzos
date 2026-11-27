#!/usr/bin/env python3
"""test_theme.py — 设成明亮主题后重启, 看控制台/标签栏是不是浅色"""
import os, sys, time, shutil
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

DISK = os.path.join(T.BASE, "testdisk.ext2")
RUN = os.path.join(T.BASE, "theme_disk.ext2")


def boot(tag, port):
    ser = os.path.join(T.BASE, tag + "-serial.log")
    if os.path.exists(ser):
        os.remove(ser)
    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-drive", "id=disk0,file=" + RUN.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + ser,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % port, "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    return p, ser


def main():
    shutil.copyfile(DISK, RUN)

    p, ser = boot("th1", 5576)
    try:
        if not T.wait_prompt(ser):
            print("round1 没起来")
            return 2
        m = T.Mon(5576)
        time.sleep(1)
        m.type("settings\n"); time.sleep(6)
        m.key("3"); time.sleep(2)          # 外观页
        m.key("ret"); time.sleep(4)        # 跟随系统 -> 明亮
        m.shot("theme-set-light")
        m.key("esc"); time.sleep(2)
        m.shot("theme-after-exit")
        m.type("cat /mnt/settings.conf\n"); time.sleep(3)
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()

    p, ser = boot("th2", 5577)
    try:
        if not T.wait_prompt(ser):
            print("round2 没起来")
            return 2
        m = T.Mon(5577)
        time.sleep(2)
        m.shot("theme-light-boot")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
