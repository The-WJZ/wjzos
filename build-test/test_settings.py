#!/usr/bin/env python3
"""
test_settings.py — 在内核里真的开一次 `settings` 页: 切页、改主题、退出、cat 回读。
截图落在 build-test/settings-*.png
"""
import os
import socket
import subprocess
import sys
import time
import zlib

BASE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO = os.path.join(BASE, "wjzos-initrd.iso")
SERIAL = os.path.join(BASE, "settings-serial.log")
PORT = 5560

KEYMAP = {"/": "slash", ".": "dot", " ": "spc", "\n": "ret"}


def ppm_to_png(ppm, png):
    with open(ppm, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    w, h = [int(x) for x in parts[1].split()]
    raw = parts[3]
    rows = [b"\x00" + raw[y * w * 3:(y + 1) * w * 3] for y in range(h)]
    body = b"".join(rows)

    def chunk(tag, payload):
        return (len(payload).to_bytes(4, "big") + tag + payload +
                zlib.crc32(tag + payload).to_bytes(4, "big"))

    png_data = b"\x89PNG\r\n\x1a\n"
    png_data += chunk(b"IHDR", w.to_bytes(4, "big") + h.to_bytes(4, "big") +
                      bytes([8, 2, 0, 0, 0]))
    png_data += chunk(b"IDAT", zlib.compress(body, 6))
    png_data += chunk(b"IEND", b"")
    with open(png, "wb") as f:
        f.write(png_data)
    print("截图:", png, "(%dx%d)" % (w, h))


class Mon:
    def __init__(self, port, timeout=40):
        t0 = time.time()
        while True:
            try:
                self.s = socket.create_connection(("127.0.0.1", port), 2)
                break
            except OSError:
                if time.time() - t0 > timeout:
                    raise
                time.sleep(0.5)
        time.sleep(0.5)
        try:
            self.s.recv(65536)
        except socket.timeout:
            pass

    def cmd(self, line, wait=0.05):
        self.s.sendall(line.encode() + b"\n")
        time.sleep(wait)
        try:
            self.s.setblocking(False)
            while True:
                if not self.s.recv(65536):
                    break
        except BlockingIOError:
            pass
        except OSError:
            pass
        finally:
            self.s.setblocking(True)

    def key(self, name, wait=0.15):
        self.cmd("sendkey " + name, wait)

    def type(self, text, per=0.12):
        for ch in text:
            self.key(KEYMAP.get(ch, ch), per)

    def shot(self, name):
        ppm = os.path.join(BASE, name + ".ppm")
        if os.path.exists(ppm):
            os.remove(ppm)
        self.cmd("screendump " + ppm.replace("\\", "/"), wait=1.5)
        time.sleep(1.0)
        if os.path.exists(ppm) and os.path.getsize(ppm) > 0:
            ppm_to_png(ppm, os.path.join(BASE, name + ".png"))
            os.remove(ppm)
            return True
        print("screendump 失败:", name)
        return False


def wait_prompt(path, needle=b"help", timeout=240):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if os.path.exists(path):
            with open(path, "rb") as f:
                if needle in f.read():
                    return True
        time.sleep(1)
    return False


def main():
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    args = [QEMU, "-cdrom", ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-serial", "file:" + SERIAL,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT, "-no-reboot"]
    p = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
    try:
        print("等 shell ...")
        if not wait_prompt(SERIAL):
            print("没有等到提示符")
            return 2
        print("shell 就绪")
        m = Mon(PORT)
        time.sleep(1.0)

        m.type("settings\n")
        time.sleep(5.0)
        m.shot("settings-general")           # 启动页（浅色）

        m.key("tab"); m.key("tab")           # 0→1→2: 外观页
        time.sleep(1.5)
        m.shot("settings-appearance")        # 外观页，theme 选中

        m.key("ret"); time.sleep(1.2)        # 跟随系统 → 明亮
        m.key("ret"); time.sleep(3.0)        # 明亮 → 暗色
        m.shot("settings-dark")              # 暗色即时生效

        m.key("4"); time.sleep(1.5)          # 输入页 (第 4 页)
        m.shot("settings-input")

        m.key("esc"); time.sleep(2.0)        # 退出，回终端
        m.type("cat /etc/settings.conf\n")
        time.sleep(3.0)
        m.shot("settings-cat")

        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()

    print("--- 串口尾部 ---")
    with open(SERIAL, "rb") as f:
        print(f.read()[-800:].decode("utf-8", "replace"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
