#!/usr/bin/env python3
"""test_settings8.py — 改 start_mode, 看 /mnt 镜像与重开回读"""
import os, sys, time, shutil
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

SERIAL = os.path.join(T.BASE, "settings8-serial.log")


def main():
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    disk = os.path.join(T.BASE, "testdisk.ext2")
    run = os.path.join(T.BASE, "testdisk_run.ext2")
    shutil.copyfile(disk, run)
    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-drive", "id=disk0,file=" + run.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + SERIAL,
            "-monitor", "tcp:127.0.0.1:5568,server,nowait", "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    try:
        if not T.wait_prompt(SERIAL):
            return 2
        m = T.Mon(5568)
        time.sleep(1)
        m.type("mount ext2 /mnt\n"); time.sleep(3)
        m.type("settings\n"); time.sleep(6)
        m.key("right"); time.sleep(4)          # start_mode: 桌面 → 命令行
        m.shot("s8-changed")
        m.key("esc"); time.sleep(2)
        m.type("cat /mnt/settings.conf\n"); time.sleep(3)
        m.type("settings\n"); time.sleep(6)
        m.shot("s8-reopen")                    # 应该显示「命令行」
        m.key("esc"); time.sleep(2)
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()
    print(open(SERIAL, "rb").read()[-1200:].decode("utf-8", "replace"))


if __name__ == "__main__":
    sys.exit(main())
