#!/usr/bin/env python3
"""test_touch2.py — UTM 触控适配回归 (绝对坐标 + 按键 + USB Hub 展开)

用法:
    python test_touch2.py direct    # 只挂 usb-tablet (直连根端口)
    python test_touch2.py hub       # usb-kbd + usb-tablet -> QEMU 自动插 Hub

证据链:
  1. 串口: [usb] 端口/集线器 枚举日志
  2. 串口: wkz 绝对指针报告 (raw -> 屏幕)
  3. 截图: 光标搬到右上角 / 点 ✕ 后浏览器关掉
  4. 截图: pkg install vm / pkg run vm (CPUID 面板)
"""
import json
import os
import socket
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wjz_boot_test import BASE, ISO, SERIAL, MON_PORT, Monitor, wait_prompt, ppm_to_png

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
DISK = os.path.join(BASE, "testdisk.ext2")
QMP_PORT = 6666
W, H = 1024, 768
MAXV = 32767


def raw(x, y):
    return int(x * MAXV / (W - 1)), int(y * MAXV / (H - 1))


class QMP:
    def __init__(self, port, timeout=30):
        deadline = time.time() + timeout
        while True:
            try:
                self.s = socket.create_connection(("127.0.0.1", port), 2)
                break
            except OSError:
                if time.time() > deadline:
                    raise
                time.sleep(0.5)
        self.s.settimeout(10)
        self.buf = b""
        self._read()
        self.cmd("qmp_capabilities")

    def _read(self):
        while b"\n" not in self.buf:
            self.buf += self.s.recv(65536)
        line, self.buf = self.buf.split(b"\n", 1)
        return json.loads(line)

    def cmd(self, name, args=None):
        msg = {"execute": name}
        if args is not None:
            msg["arguments"] = args
        self.s.sendall(json.dumps(msg).encode() + b"\n")
        while True:
            r = self._read()
            if "event" in r:
                continue
            return r

    def abs_to(self, sx, sy):
        rx, ry = raw(sx, sy)
        return self.cmd("input-send-event", {"events": [
            {"type": "abs", "data": {"axis": "x", "value": rx}},
            {"type": "abs", "data": {"axis": "y", "value": ry}},
        ]})

    def click(self):
        self.cmd("input-send-event", {"events": [
            {"type": "btn", "data": {"down": True, "button": "left"}}]})
        time.sleep(0.25)
        self.cmd("input-send-event", {"events": [
            {"type": "btn", "data": {"down": False, "button": "left"}}]})


def shot(mon, tag):
    ppm = os.path.join(BASE, tag + ".ppm")
    if os.path.exists(ppm):
        os.remove(ppm)
    mon.cmd("screendump " + ppm.replace("\\", "/"), wait=1.0)
    time.sleep(1.0)
    if os.path.exists(ppm) and os.path.getsize(ppm) > 0:
        ppm_to_png(ppm, os.path.join(BASE, tag + ".png"))
        os.remove(ppm)
        return True
    print("screendump 没生成文件:", tag)
    return False


def main():
    topo = (sys.argv[1] if len(sys.argv) > 1 else "hub").lower()
    tag = "t_" + topo

    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    dev = ["-usb", "-device", "usb-tablet"]
    if topo == "hub":                      # 键盘先占根端口 -> QEMU 自动加 Hub
        dev = ["-usb", "-device", "usb-kbd", "-device", "usb-tablet"]

    args = [QEMU, "-cdrom", ISO, "-m", "1G", "-display", "none", "-vga", "std"] + dev + [
        "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
        "-drive", "id=disk0,file=" + DISK.replace("\\", "/") + ",format=raw,if=virtio",
        "-serial", "file:" + SERIAL,
        "-monitor", "tcp:127.0.0.1:%d,server,nowait" % MON_PORT,
        "-qmp", "tcp:127.0.0.1:%d,server,nowait" % QMP_PORT,
        "-no-reboot"]
    proc = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        if not wait_prompt(SERIAL, timeout=240):
            print("起不来; 串口尾部:")
            if os.path.exists(SERIAL):
                with open(SERIAL, "rb") as f:
                    print(f.read()[-3000:].decode("utf-8", "replace"))
            return 2
        print("shell 就绪 (%s)" % topo)
        mon = Monitor(MON_PORT)
        qmp = QMP(QMP_PORT)
        time.sleep(0.5)

        # 1) 光标搬家: 右上角 -> 左下角
        qmp.abs_to(1000, 30)
        time.sleep(1.2)
        shot(mon, tag + "_corner_tr")
        qmp.abs_to(60, 730)
        time.sleep(1.2)
        shot(mon, tag + "_corner_bl")

        # 2) 开浏览器, 用 ✕ 验证按键 (in_close_button: x>=984, y in 6..46)
        mon.type("browser http://example.com/\n")
        time.sleep(8.0)
        shot(mon, tag + "_browser")
        qmp.abs_to(1002, 26)
        time.sleep(1.0)
        shot(mon, tag + "_hover_close")
        qmp.click()
        time.sleep(2.0)
        shot(mon, tag + "_after_click")

        # 3) 虚拟机面板 app
        mon.type("pkg install vm\n")
        time.sleep(4.0)
        mon.type("pkg run vm\n")
        time.sleep(5.0)
        shot(mon, tag + "_vm")
        mon.type("pkg installed\n")
        time.sleep(2.0)
        shot(mon, tag + "_vm_installed")

        mon.cmd("quit", wait=0.2)
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()

    with open(SERIAL, "rb") as f:
        data = f.read().decode("utf-8", "replace")
    print("--- 串口关键行 ---")
    for line in data.splitlines():
        low = line.lower()
        if ("usb" in low or "绝对" in low or "报告描述符" in line
                or "vm" in low or "pkg" in low or "hub" in low):
            print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
