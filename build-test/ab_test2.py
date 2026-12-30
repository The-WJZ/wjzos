#!/usr/bin/env python3
"""ab_test2.py — 当前版本 A/B 自更新闭环 (0.1.16 ISO 基底 -> 0.1.17 内核载荷)

流程:
  1) 把 0.1.16 混合 ISO 当作可写 virtio 硬盘启动, 默认槽 A
  2) account server 10.0.2.2:8081; update -i -> 下载 0.1.17 内核/initrd 写 B 槽并校验 SHA256
  3) reboot -> GRUB 默认 B -> 确认 "当前 b" + 0.1.17
  4) reboot 时在 GRUB 菜单手选 A -> 确认回滚后 "当前 a" + 0.1.16
"""
import os, shutil, subprocess, sys, time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

QEMU = T.QEMU
SRC = os.path.join(BASE, "wjzos-hybrid.iso")
DISK = os.path.join(BASE, "ab2-disk.img")
SERIAL = os.path.join(BASE, "ab2-serial.log")
PORT = 4821
KEYS = {" ": "spc", "-": "minus", "/": "slash", ".": "dot", ":": "shift-semicolon",
        "_": "shift-minus", "=": "equal", ",": "comma", "\n": "ret"}


def typ(m, text, per=0.12):
    for ch in text:
        m.key(KEYS.get(ch, ch), per)


def read_tail(mark=0):
    try:
        with open(SERIAL, "r", errors="replace") as f:
            return f.read()[mark:]
    except OSError:
        return ""


def wait_for(needle, timeout, mark=0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if needle in read_tail(mark):
            return time.time() - t0
        time.sleep(0.5)
    return None


def main():
    shutil.copyfile(SRC, DISK)
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    args = [QEMU, "-M", "q35,usb=on", "-m", "512", "-display", "none",
            "-serial", "file:" + SERIAL, "-no-shutdown",
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-device", "usb-kbd", "-vga", "std",
            "-drive", "file=%s,format=raw,if=virtio" % DISK,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT]
    p = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
    try:
        t = wait_for("当前 a", 240)
        print("boot1 slot a:", t, "0.1.16" in read_tail(), flush=True)
        if t is None:
            print(read_tail()[-2000:])
            return 1
        m = T.Mon(PORT)
        time.sleep(1)
        m.shot("ab2-boot-a")
        # 默认启动进图形桌面: 按 3 选中终端, 回车退出桌面回到 shell
        m.key("3", 0.2); m.key("ret", 0.2)
        print("shell after desktop:", wait_for("wjz@os", 30, 0), flush=True)
        time.sleep(1)

        typ(m, "account server 10.0.2.2:8081\n"); time.sleep(2.5)
        typ(m, "update -i\n")
        t = wait_for("已切到槽 b", 180, 0)
        print("install b:", t, flush=True)
        m.shot("ab2-install")
        tail = read_tail()
        print("install log:", tail[tail.find("安装更新到本机"):][:650], flush=True)
        if t is None:
            print(tail[-1800:])
            return 1

        mark = len(read_tail())
        typ(m, "reboot\n")
        t = wait_for("当前 b", 180, mark)
        print("boot2 slot b:", t, flush=True)
        m.shot("ab2-boot-b")
        seg = read_tail(mark)
        print("boot2 version:", "0.1.17" in seg, "WJZOS 0.1.17" in seg, flush=True)
        if t is None:
            print(seg[-1800:])
            return 1
        m.key("3", 0.2); m.key("ret", 0.2)
        print("shell after desktop B:", wait_for("wjz@os", 30, mark), flush=True)
        time.sleep(1)

        mark = len(read_tail())
        typ(m, "reboot\n")
        g = wait_for("GNU GRUB", 120, mark)
        print("grub menu:", g, flush=True)
        if g is not None:
            time.sleep(0.4)
            m.key("up", 0.25)
            m.key("ret", 0.25)
            t = wait_for("当前 a", 180, mark)
            print("rollback slot a:", t, flush=True)
            m.shot("ab2-rollback-a")
            seg = read_tail(mark)
            print("rollback version:", "0.1.16" in seg, flush=True)
            if t is None:
                print(seg[-1800:])
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())