#!/usr/bin/env python3
"""设置页「账户」页截图 + 点注册后自动退出并进入注册向导"""
import os, sys, time, shutil
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

DISK = os.path.join(T.BASE, "testdisk.ext2")
RUN = os.path.join(T.BASE, "accset_disk.ext2")


def main():
    shutil.copyfile(DISK, RUN)
    ser = os.path.join(T.BASE, "accset-serial.log")
    if os.path.exists(ser):
        os.remove(ser)
    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-drive", "id=disk0,file=" + RUN.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + ser,
            "-monitor", "tcp:127.0.0.1:5597,server,nowait", "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    try:
        if not T.wait_prompt(ser):
            print("没起来"); return 2
        m = T.Mon(5597)
        time.sleep(1)
        m.type("settings\n"); time.sleep(6)
        m.key("6"); time.sleep(2)
        m.shot("acc-settings-page")

        m.key("down"); m.key("down"); m.key("down"); time.sleep(0.6)  # 到「注册账号」
        m.key("ret"); time.sleep(3)
        m.shot("acc-settings-after-register")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
