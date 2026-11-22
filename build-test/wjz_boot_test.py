#!/usr/bin/env python3
"""
wjz_boot_test.py — 启动 ISO, 自动敲命令, 截图

单纯跑 ISO 只能看到开机日志; `run` / `cat` 需要真的敲键盘。QEMU 的
monitor 提供 sendkey, 所以这里:
  1. 起 qemu (serial 写文件, -display none 但要 screendump)
  2. 轮询串口日志等 shell 起来
  3. 通过 monitor 敲命令
  4. screendump 出 PPM, 顺手转成 PNG (只用 zlib, 不依赖 PIL)
  5. quit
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
DISK = os.path.join(BASE, "testdisk.ext2")
SERIAL = os.path.join(BASE, "test-serial.log")
MON_PORT = 5555

KEYMAP = {"/": "slash", ".": "dot", " ": "spc", "\n": "ret", "-": "minus",
          "_": "shift-minus", ",": "comma", ":": "shift-semicolon"}


def ppm_to_png(ppm_path, png_path):
    with open(ppm_path, "rb") as f:
        data = f.read()
    # P6\n<w> <h>\n255\n
    parts = data.split(b"\n", 3)
    assert parts[0] == b"P6", parts[0]
    w, h = [int(x) for x in parts[1].split()]
    maxval = int(parts[2])
    assert maxval == 255
    raw = parts[3]
    rows = []
    for y in range(h):
        row = raw[y * w * 3:(y + 1) * w * 3]
        rows.append(b"\x00" + row)      # PNG 每行前面一个 filter 字节
    body = b"".join(rows)

    def chunk(tag, payload):
        return (len(payload).to_bytes(4, "big") + tag +
                payload + zlib.crc32(tag + payload).to_bytes(4, "big"))

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", w.to_bytes(4, "big") + h.to_bytes(4, "big") +
                 bytes([8, 2, 0, 0, 0]))
    png += chunk(b"IDAT", zlib.compress(body, 6))
    png += chunk(b"IEND", b"")
    with open(png_path, "wb") as f:
        f.write(png)
    print("截图: %s (%dx%d)" % (png_path, w, h))


class Monitor:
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
        time.sleep(0.5)
        self.s.recv(65536)              # 丢掉欢迎信息

    def cmd(self, text, wait=0.05):
        self.s.sendall(text.encode() + b"\n")
        time.sleep(wait)
        try:
            self.s.setblocking(False)
            while True:
                d = self.s.recv(65536)
                if not d:
                    break
        except BlockingIOError:
            pass
        except OSError:
            pass
        finally:
            self.s.setblocking(True)

    def type(self, text, per_key=0.03):
        for ch in text:
            self.cmd("sendkey " + KEYMAP.get(ch, ch), per_key)


def wait_prompt(path, needle=b"help", timeout=180):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if os.path.exists(path):
            with open(path, "rb") as f:
                if needle in f.read():
                    return True
        time.sleep(1)
    return False


def count_marker(path, marker=b"wjz@os:/#"):
    try:
        with open(path, "rb") as f:
            return f.read().count(marker)
    except FileNotFoundError:
        return 0


def timed_command(mon, serial, command, warmup=1.5, timeout=180):
    """敲一条命令, 量到提示符重新出现为止 (包含 QEMU 软件模拟的全部开销)"""
    time.sleep(warmup)
    before = count_marker(serial)
    t0 = time.time()
    mon.type(command + "\n")
    while time.time() - t0 < timeout:
        if count_marker(serial) >= before + 2:      # 一次是回显, 一次是结束提示符
            return time.time() - t0
        time.sleep(0.2)
    return -1


def main():
    if not os.path.exists(ISO):
        print("没有 ISO:", ISO)
        return 1
    if os.path.exists(SERIAL):
        os.remove(SERIAL)

    args = [
        QEMU, "-cdrom", ISO, "-m", "1G",
        "-display", "none", "-vga", "std",
        "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
        "-drive", "id=disk0,file=" + DISK.replace("\\", "/") + ",format=raw,if=virtio",
        "-serial", "file:" + SERIAL,
        "-monitor", "tcp:127.0.0.1:%d,server,nowait" % MON_PORT,
        "-no-reboot",
    ]
    print("启动 QEMU (纯 TCG, 到 shell 大概 40 秒)...")
    proc = subprocess.Popen(args, cwd=BASE,
                            stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)

    try:
        if not wait_prompt(SERIAL):
            print("等不到 shell 提示符; 串口日志尾部:")
            if os.path.exists(SERIAL):
                with open(SERIAL, "rb") as f:
                    print(f.read()[-2000:].decode("utf-8", "replace"))
            return 2

        print("shell 已就绪, 开始敲命令")
        mon = Monitor(MON_PORT)
        time.sleep(0.5)

        mon.type("cat /etc/welcome.txt\n")
        time.sleep(1.0)
        mon.type("ls /bin\n")
        time.sleep(1.0)
        mon.type("run /bin/hello.elf\n")
        time.sleep(6.0)
        mon.type("python /etc/hello.py\n")
        time.sleep(3.0)
        mon.type("run /bin/badptr.elf\n")
        time.sleep(8.0)

        # 边界测试结果单独截一张 (它是这次改动的直接证据)
        ppm2 = os.path.join(BASE, "badptr.ppm")
        if os.path.exists(ppm2):
            os.remove(ppm2)
        mon.cmd("screendump " + ppm2.replace("\\", "/"), wait=1.0)
        time.sleep(1.0)
        if os.path.exists(ppm2) and os.path.getsize(ppm2) > 0:
            ppm_to_png(ppm2, os.path.join(BASE, "badptr.png"))
            os.remove(ppm2)

        mon.type("cat /tmp/bad.txt\n")
        time.sleep(2.0)

        # 磁盘: virtio-blk + ext2
        mon.type("blk\n")
        time.sleep(1.5)
        mon.type("mount\n")
        time.sleep(1.5)
        mon.type("ls /mnt\n")
        time.sleep(2.0)
        mon.type("cat /mnt/hello.txt\n")
        time.sleep(2.0)
        mon.type("cat /mnt/sub/notes.txt\n")
        time.sleep(2.0)
        mon.type("cat /mnt/readme.md\n")
        time.sleep(2.5)
        mon.type("run /mnt/app.elf\n")
        time.sleep(6.0)

        ppm4 = os.path.join(BASE, "app.ppm")
        if os.path.exists(ppm4):
            os.remove(ppm4)
        mon.cmd("screendump " + ppm4.replace("\\", "/"), wait=1.0)
        time.sleep(1.0)
        if os.path.exists(ppm4) and os.path.getsize(ppm4) > 0:
            ppm_to_png(ppm4, os.path.join(BASE, "app-run.png"))
            os.remove(ppm4)

        ppm3 = os.path.join(BASE, "disk.ppm")
        if os.path.exists(ppm3):
            os.remove(ppm3)
        mon.cmd("screendump " + ppm3.replace("\\", "/"), wait=1.0)
        time.sleep(1.0)
        if os.path.exists(ppm3) and os.path.getsize(ppm3) > 0:
            ppm_to_png(ppm3, os.path.join(BASE, "disk.png"))
            os.remove(ppm3)

        sec = timed_command(mon, SERIAL, "cat /etc/big.txt")
        print("600 行 cat 耗时(墙钟): %.1f 秒" % sec)
        time.sleep(2.0)

        ppm = os.path.join(BASE, "run-hello.ppm")
        if os.path.exists(ppm):
            os.remove(ppm)
        mon.cmd("screendump " + ppm.replace("\\", "/"), wait=1.0)
        time.sleep(1.0)
        if os.path.exists(ppm) and os.path.getsize(ppm) > 0:
            ppm_to_png(ppm, os.path.join(BASE, "run-hello.png"))
            os.remove(ppm)
        else:
            print("screendump 没生成文件")

        # ── 浏览器 (放最后: 它会阻塞 shell 直到退出) ──
        mon.type("net get http://example.com\n")
        time.sleep(6.0)
        mon.type("browser http://example.com\n")
        time.sleep(12.0)

        for tag in ("browser1", "browser2"):
            shot = os.path.join(BASE, tag + ".ppm")
            if os.path.exists(shot):
                os.remove(shot)
            mon.cmd("screendump " + shot.replace("\\", "/"), wait=1.0)
            time.sleep(1.0)
            if os.path.exists(shot) and os.path.getsize(shot) > 0:
                ppm_to_png(shot, os.path.join(BASE, tag + ".png"))
                os.remove(shot)
            if tag == "browser1":
                # 关掉浏览器(ESC), 再打开起始页截一张
                mon.type("\n")
                time.sleep(1.0)

        mon.cmd("quit", wait=0.2)
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()

    print("--- 串口日志尾部 ---")
    with open(SERIAL, "rb") as f:
        tail = f.read()[-3000:]
    print(tail.decode("utf-8", "replace"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
