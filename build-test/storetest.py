"""
storetest.py — 起内核, 通过 QEMU monitor 发键盘命令, 验证 store 命令
用法: python storetest.py <串口日志名> [命令1] [命令2] ...
"""
import os
import shutil
import socket
import subprocess
import sys
import time

ROOT = r"E:\wjzos"
HERE = os.path.join(ROOT, "build-test")
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
KERNEL = os.path.join(ROOT, "WJZKernel", "WJZKernel.elf")
DISK = os.path.join(HERE, "disk64.img")
PORT = 4621

KEYS = {" ": "spc", "-": "minus", "/": "slash", ".": "dot", ":": "shift-semicolon",
        "_": "shift-minus", "=": "equal", ",": "comma"}


def monitor():
    for _ in range(160):
        try:
            s = socket.create_connection(("127.0.0.1", PORT), timeout=2)
            s.settimeout(1.5)
            return s
        except OSError:
            time.sleep(0.25)
    raise RuntimeError("monitor 连不上")


def cmd(s, line, wait=0.3):
    try:
        s.sendall((line + "\n").encode())
    except OSError:
        return
    time.sleep(wait)


def type_text(s, text):
    for ch in text:
        cmd(s, "sendkey " + KEYS.get(ch, ch), 0.06)
    time.sleep(0.25)
    cmd(s, "sendkey ret", 0.3)


def main():
    tag = sys.argv[1]
    commands = sys.argv[2:]
    serial = os.path.join(HERE, tag + "-serial.log")
    shot = os.path.join(HERE, tag + ".ppm")
    for f in (serial, shot):
        if os.path.exists(f):
            os.remove(f)

    iso = os.path.join(HERE, "wjzos-hybrid.iso")
    args = [QEMU, "-M", "q35,usb=on", "-m", "512", "-display", "none",
            "-boot", "d", "-cdrom", iso,
            "-serial", "file:" + serial,
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-device", "usb-kbd", "-vga", "std", "-no-reboot",
            "-drive", "file=%s,format=raw,if=virtio" % DISK,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT]
    errlog = open(os.path.join(HERE, tag + "-qemu-err.log"), "w")
    p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=errlog)

    try:
        s = monitor()
        # 等 shell 提示符
        t0 = time.time()
        ready = False
        while time.time() - t0 < 240:
            time.sleep(2)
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
            print(open(serial, errors="replace").read()[-1500:])
            return

        for c in commands:
            print(">>>", c)
            type_text(s, c)
            time.sleep(float(os.environ.get("CMD_WAIT", "8")))

        cmd(s, "screendump " + shot, 2.0)
        cmd(s, "quit", 0.3)
    finally:
        time.sleep(0.5)
        if p.poll() is None:
            p.kill()
        errlog.close()

    txt = open(serial, errors="replace").read()
    print("---- 串口尾部 ----")
    print(txt[-4000:])
    if os.path.exists(shot):
        try:
            from PIL import Image
            png = shot.replace(".ppm", ".png")
            Image.open(shot).save(png)
            print("截图:", png, os.path.getsize(png))
        except Exception as e:
            print("截图失败:", e)


if __name__ == "__main__":
    main()
