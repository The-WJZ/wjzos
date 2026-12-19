#!/usr/bin/env python3
"""ab_test.py — 第三档回归: ISO 当可写 virtio 盘, update -i 写 B 槽并重启"""
import os, shutil, subprocess, sys, time, json, socket

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

QEMU = T.QEMU
SRC = os.path.join(BASE, "wjzos-hybrid.iso")
DISK = os.path.join(BASE, "ab-disk.img")
PORT = 4641
KEYS = {" ": "spc", "-": "minus", "/": "slash", ".": "dot", ":": "shift-semicolon",
        "_": "shift-minus", "=": "equal", ",": "comma", "\n": "ret"}


def typ(m, text, per=0.12):
    for ch in text:
        m.key(KEYS.get(ch, ch), per)


def tail(path, mark=0):
    try:
        return open(path, "r", errors="replace").read()[mark:]
    except OSError:
        return ""


def wait_for(serial, needle, timeout, mark=0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if needle in tail(serial, mark):
            return time.time() - t0
        time.sleep(2)
    return None


def main():
    shutil.copyfile(SRC, DISK)
    serial = os.path.join(BASE, "ab-serial.log")
    if os.path.exists(serial):
        os.remove(serial)
    args = [QEMU, "-M", "q35,usb=on", "-m", "512", "-display", "none",
            "-serial", "file:" + serial, "-no-shutdown",
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-device", "usb-kbd", "-vga", "std",
            "-drive", "file=%s,format=raw,if=virtio" % DISK,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT]
    p = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
    try:
        if not T.wait_prompt(serial, timeout=300):
            print("第一段没有等到 shell")
            print(tail(serial)[-2000:])
            return
        m = T.Mon(PORT)
        time.sleep(1)
        print("boot1 slot:", "a" if "当前 a" in tail(serial) else "?")
        m.shot("ab-boot-a")

        typ(m, "account server 10.0.2.2:8080\n"); time.sleep(3)
        typ(m, "update -i\n")
        t = wait_for(serial, "已切到槽 b", 420)
        print("install b:", t)
        m.shot("ab-install")
        if t is None:
            print(tail(serial)[-2500:])
            return

        mark = len(tail(serial))
        typ(m, "reboot\n"); time.sleep(2)
        t = wait_for(serial, "当前 b", 300, mark)
        print("boot2 slot b:", t)
        m.shot("ab-boot-b")
        if t is None:
            print(tail(serial)[-2500:])
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
    print("--- tail ---")
    print(tail(serial)[-3000:])


if __name__ == "__main__":
    main()
