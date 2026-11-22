"""
qboot.py — 启动 ISO, 通过 QEMU monitor 截图 + 串口日志看内核到底跑没跑
用法: python qboot.py [等待秒数] [sendkey 文本]
"""
import os
import socket
import subprocess
import sys
import time

ROOT = r"E:\wjzos"
OUT = os.path.join(ROOT, "build-test")
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO = os.path.join(OUT, "wjzos-new.iso")
SER = os.path.join(OUT, "serial.log")
SHOT = os.path.join(OUT, "screen.ppm")
PORT = 5557


def monitor():
    for _ in range(120):
        try:
            s = socket.create_connection(("127.0.0.1", PORT), timeout=2)
            s.settimeout(1.5)
            return s
        except OSError:
            time.sleep(0.25)
    raise RuntimeError("monitor 连不上")


def cmd(s, line, wait=0.4):
    try:
        s.sendall((line + "\n").encode())
    except OSError:
        return ""
    time.sleep(wait)
    try:
        return s.recv(65536).decode("latin-1", "replace")
    except (socket.timeout, OSError):
        return ""


def main():
    wait = int(sys.argv[1]) if len(sys.argv) > 1 else 20
    text = sys.argv[2] if len(sys.argv) > 2 else None

    for f in (SER, SHOT):
        if os.path.exists(f):
            os.remove(f)

    mode = os.environ.get("QBOOT_MODE", "cd")
    iso = os.environ.get("QBOOT_ISO", ISO)
    if mode == "hdd":
        # 把 ISO 当成硬盘 (模拟 dd 到 U 盘的效果)
        boot = ["-drive", "file=%s,format=raw,if=ide,index=0" % iso, "-boot", "c"]
    else:
        boot = ["-cdrom", iso, "-boot", "d"]
    args = [QEMU, "-m", "2G",
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-display", "gtk",
            "-serial", "file:" + SER,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT,
            "-no-reboot"] + boot
    p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    shot = None
    try:
        s = monitor()
        time.sleep(1)
        print("等待 %d 秒 ..." % wait)
        time.sleep(wait)
        if text:
            KEYS = {" ": "spc", "\n": "ret", "-": "minus", "/": "slash", ".": "dot",
        ":": "shift-semicolon", "(": "shift-9", ")": "shift-0", "+": "shift-equal",
        "*": "shift-8", "=": "equal", ",": "comma", "_": "shift-minus",
        "!": "shift-1", ">": "shift-dot", "<": "shift-comma",
        "\"": "shift-apostrophe", "'": "apostrophe", "[": "bracketleft",
        "]": "bracketright", "#": "shift-3", "%": "shift-5"}
            for ch in text:
                cmd(s, "sendkey " + KEYS.get(ch, ch), 0.08)
            time.sleep(0.3)
            cmd(s, "sendkey ret", 0.3)
            time.sleep(int(os.environ.get("WAIT_CMD", "6")))
        cmd(s, "screendump " + SHOT, 2.0)
        shot = SHOT
        cmd(s, "quit", 0.3)
    finally:
        time.sleep(0.5)
        if p.poll() is None:
            p.kill()

    print("串口字节:", os.path.getsize(SER) if os.path.exists(SER) else 0)
    if os.path.exists(SER):
        print("---- 串口日志(尾 3000) ----")
        print(open(SER, "rb").read().decode("utf-8", "replace")[-3000:])
    if shot and os.path.exists(shot):
        # PPM -> PNG
        try:
            from PIL import Image
            png = shot.replace(".ppm", ".png")
            Image.open(shot).save(png)
            print("截图:", png, os.path.getsize(png), "bytes")
        except Exception as e:
            print("截图转换失败:", e)
    else:
        print("没有截图")


if __name__ == "__main__":
    main()
