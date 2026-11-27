#!/usr/bin/env python3
"""test_login.py — 登录页全流程: 设密码 → logout → 错三次 → 输对 → 重启还在"""
import os, sys, time, shutil
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

DISK = os.path.join(T.BASE, "testdisk.ext2")
RUN = os.path.join(T.BASE, "login_disk.ext2")


def boot(tag, port, disk=True):
    ser = os.path.join(T.BASE, tag + "-serial.log")
    if os.path.exists(ser):
        os.remove(ser)
    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-serial", "file:" + ser,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % port, "-no-reboot"]
    if disk:
        args[args.index("-serial"):args.index("-serial")] = [
            "-drive", "id=disk0,file=" + RUN.replace("\\", "/") + ",format=raw,if=virtio"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    return p, ser


def kill(p):
    try:
        p.wait(timeout=10)
    except T.subprocess.TimeoutExpired:
        p.kill()


def main():
    shutil.copyfile(DISK, RUN)

    # ① 设密码
    p, ser = boot("lg1", 5580)
    try:
        if not T.wait_prompt(ser):
            print("round1 没起来"); return 2
        m = T.Mon(5580)
        time.sleep(1)
        m.type("passwd\n"); time.sleep(1.5)
        m.type("abc123\n"); time.sleep(1)
        m.type("abc123\n"); time.sleep(2)
        m.shot("login-set-passwd")
        m.type("cat /mnt/passwd\n"); time.sleep(2.5)
        m.shot("login-passwd-cat")

        # ② logout → 登录页
        m.type("logout\n"); time.sleep(2.5)
        m.shot("login-page")

        # ③ 错三次
        for i in range(3):
            m.type("\n"); time.sleep(0.8)      # 用户名用默认
            m.type("wrong\n"); time.sleep(1.2)
        time.sleep(1.0)
        m.shot("login-fail3")

        # ④ 回车再来, 这次输对
        m.type("\n"); time.sleep(0.8)
        m.type("\n"); time.sleep(0.8)
        m.type("abc123\n"); time.sleep(2.5)
        m.shot("login-ok")
        m.cmd("quit", 0.2)
    finally:
        kill(p)

    # ⑤ 重启, 同一块盘: 开机就该是登录页
    p, ser = boot("lg2", 5581)
    try:
        time.sleep(30)
        m = T.Mon(5581)
        m.shot("login-after-reboot")
        m.type("\n"); time.sleep(0.8)
        m.type("abc123\n"); time.sleep(2.5)
        m.shot("login-reboot-ok")
        m.cmd("quit", 0.2)
    finally:
        kill(p)

    # ⑥ 无盘启动回归: 没有 /mnt/passwd, 默认 wjz 免密 → 直接进 shell
    p, ser = boot("lg3", 5582, disk=False)
    try:
        ok = T.wait_prompt(ser, timeout=180)
        print("no-disk prompt:", ok)
    finally:
        kill(p)

    return 0


if __name__ == "__main__":
    sys.exit(main())
