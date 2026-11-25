#!/usr/bin/env python3
"""test_touch.py — UTM 触控/数位板 (usb-tablet, proto=0) 适配回归

做的事:
  1. 起 QEMU: -usb -device usb-kbd -device usb-tablet (绝对坐标 HID, 和
     UTM 把触控接进来的方式一样)
  2. 等 shell
  3. 用 QMP input-send-event 发**绝对**坐标 (HMP 的 mouse_move 只有增量,
     对绝对设备没用), 看串口里有没有绝对指针报告 + 屏幕指针有没有搬家
  4. 截屏 → PNG, pkg install vm / pkg run vm 再截一张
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
        self._read()                       # 问候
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

    def abs_move(self, x, y):
        return self.cmd("input-send-event", {"events": [
            {"type": "abs", "data": {"axis": "x", "value": x}},
            {"type": "abs", "data": {"axis": "y", "value": y}},
        ]})

    def click(self):
        self.cmd("input-send-event", {"events": [
            {"type": "btn", "data": {"down": True, "button": "left"}}]})
        time.sleep(0.2)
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
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    args = [QEMU, "-cdrom", ISO, "-m", "1G", "-display", "none", "-vga", "std",
            # 只挂 usb-tablet: 和 QEMU 默认的自动集线器分开测, 先确认绝对指针
            # 驱动本身是对的 (键盘走 PS/2, monitor 的 sendkey 也能敲)
            "-usb", "-device", "usb-tablet",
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
        print("shell 就绪")
        mon = Monitor(MON_PORT)
        qmp = QMP(QMP_PORT)
        time.sleep(0.5)

        # 绝对坐标: 先 (85%, 25%) 再 (15%, 80%)
        qmp.abs_move(28000, 8000)
        time.sleep(1.0)
        shot(mon, "touch_a")
        qmp.abs_move(5000, 26000)
        time.sleep(1.0)
        shot(mon, "touch_b")
        qmp.click()
        time.sleep(0.5)

        # 包: 从仓库装 vm 并跑起来
        mon.type("pkg list\n")
        time.sleep(2.0)
        mon.type("pkg install vm\n")
        time.sleep(3.0)
        mon.type("pkg run vm\n")
        time.sleep(5.0)
        shot(mon, "vm_app")
        mon.type("pkg installed\n")
        time.sleep(2.0)
        shot(mon, "vm_installed")

        mon.cmd("quit", wait=0.2)
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()

    with open(SERIAL, "rb") as f:
        data = f.read().decode("utf-8", "replace")
    print("--- usb / 绝对指针 / pkg 相关 ---")
    for line in data.splitlines():
        low = line.lower()
        if ("usb" in low or "绝对" in line or "报告描述符" in line
                or "vm" in low or "pkg" in low):
            print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
