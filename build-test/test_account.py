#!/usr/bin/env python3
"""test_account.py — 设置页「账户」页改密码 → 退出 → 登录页用新密码进"""
import os, sys, time, shutil
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

DISK = os.path.join(T.BASE, "testdisk.ext2")
RUN = os.path.join(T.BASE, "account_disk.ext2")


def main():
    shutil.copyfile(DISK, RUN)
    ser = os.path.join(T.BASE, "ac1-serial.log")
    if os.path.exists(ser):
        os.remove(ser)
    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-drive", "id=disk0,file=" + RUN.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + ser,
            "-monitor", "tcp:127.0.0.1:5590,server,nowait", "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    try:
        if not T.wait_prompt(ser):
            print("没起来"); return 2
        m = T.Mon(5590)
        time.sleep(1)

        m.type("settings\n"); time.sleep(6)
        m.key("6"); time.sleep(2)                 # 账户页
        m.shot("settings-account")

        m.key("ret"); time.sleep(2)               # 点「修改」弹窗
        m.shot("settings-account-dialog")
        m.type("kk987\n"); time.sleep(1.0)
        m.type("kk987\n"); time.sleep(2.0)
        m.shot("settings-account-done")

        m.key("esc"); time.sleep(2)               # 关设置页
        m.type("cat /etc/passwd\n"); time.sleep(2)
        m.shot("settings-account-cat")

        m.type("logout\n"); time.sleep(3)
        m.shot("account-logout")
        m.type("\n"); time.sleep(0.8)
        m.type("kk987\n"); time.sleep(2.5)
        m.shot("account-login-ok")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
