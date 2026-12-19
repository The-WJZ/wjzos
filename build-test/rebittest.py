"""rebittest.py — 启动后发 reboot, 看机器是否真的复位

判断依据: QEMU 用 -no-reboot 启动, 只要客户机真的复位, QEMU 就会退出。
超时仍然活着 = 重启没生效 (或又卡住了)。

用法: python rebittest.py <tag> [超时秒]
"""
import os
import socket
import subprocess
import sys
import time

ROOT = r"E:\wjzos"
HERE = os.path.join(ROOT, "build-test")
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
PORT = 4623

KEYS = {" ": "spc"}


def monitor():
    for _ in range(120):
        try:
            s = socket.create_connection(("127.0.0.1", PORT), timeout=2)
            s.settimeout(1.5)
            return s
        except OSError:
            time.sleep(0.25)
    raise RuntimeError("monitor 连不上")


def send(s, line, wait=0.3):
    try:
        s.sendall((line + "\n").encode())
    except OSError:
        return
    time.sleep(wait)


def type_text(s, text):
    for ch in text:
        send(s, "sendkey " + KEYS.get(ch, ch), 0.06)
    time.sleep(0.2)
    send(s, "sendkey ret", 0.3)


def main():
    tag = sys.argv[1] if len(sys.argv) > 1 else "reboot"
    budget = float(sys.argv[2]) if len(sys.argv) > 2 else 25.0
    serial = os.path.join(HERE, tag + "-serial.log")
    if os.path.exists(serial):
        os.remove(serial)

    iso = os.path.join(HERE, "wjzos-hybrid.iso")
    args = [QEMU, "-M", "q35,usb=on", "-m", "512", "-display", "none",
            "-boot", "d", "-cdrom", iso,
            "-serial", "file:" + serial,
            "-device", "usb-kbd", "-no-reboot",
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT]
    errlog = open(os.path.join(HERE, tag + "-qemu-err.log"), "w")
    p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=errlog)

    try:
        s = monitor()
        t0 = time.time()
        ready = False
        while time.time() - t0 < 180:
            time.sleep(1.5)
            if p.poll() is not None:
                break
            try:
                if "wjz@os" in open(serial, errors="replace").read():
                    ready = True
                    break
            except OSError:
                pass
        print("shell ready:", ready, "%.1fs" % (time.time() - t0))
        if not ready:
            print(open(serial, errors="replace").read()[-1200:])
            return

        type_text(s, "reboot")

        t1 = time.time()
        while time.time() - t1 < budget:
            time.sleep(0.5)
            if p.poll() is not None:
                break
        exited = p.poll() is not None
        print("qemu exited after reboot:", exited, "%.1fs" % (time.time() - t1))
        if not exited:
            print("!! 还在跑, 说明复位没生效")
    finally:
        time.sleep(0.3)
        if p.poll() is None:
            p.kill()
        errlog.close()

    txt = open(serial, errors="replace").read()
    print("---- 串口尾部 ----")
    print(txt[-700:])


if __name__ == "__main__":
    main()
