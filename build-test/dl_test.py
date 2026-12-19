#!/usr/bin/env python3
"""
dl_test.py — tier 2 回归: 内核把更新 ISO 流式下载到 /mnt 并校验

  python dl_test.py console   控制台 update / update -d (下载两遍, 验证覆盖与空间回收)
  python dl_test.py ui        设置页 → 账户 → 检查更新 → 下载 (进度条截图)

测试服务器: build-test/dl_server.py (端口 8081, 假 0.1.8, 6MB)
"""
import os
import shutil
import subprocess
import sys
import time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

QEMU = T.QEMU
ISO = os.path.join(BASE, "wjzos-hybrid.iso")
DISK_SRC = os.path.join(BASE, "testdisk.ext2")
DISK = os.path.join(BASE, "testdisk_dl.ext2")
PORT = 4631

KEYS = {" ": "spc", "-": "minus", "/": "slash", ".": "dot", ":": "shift-semicolon",
        "_": "shift-minus", "=": "equal", ",": "comma", "\n": "ret"}


def start(tag):
    serial = os.path.join(BASE, tag + "-serial.log")
    if os.path.exists(serial):
        os.remove(serial)
    args = [QEMU, "-M", "q35,usb=on", "-m", "512", "-display", "none",
            "-boot", "d", "-cdrom", ISO,
            "-serial", "file:" + serial,
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-device", "usb-kbd", "-vga", "std", "-no-reboot",
            "-drive", "file=%s,format=raw,if=virtio" % DISK,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT]
    p = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
    return p, serial


def typ(m, text, per=0.12):
    for ch in text:
        m.key(KEYS.get(ch, ch), per)


def serial_text(path):
    try:
        return open(path, "r", errors="replace").read()
    except OSError:
        return ""


def wait_any(serial, needles, timeout):
    """只看调用之后新增的串口内容, 避免匹配到上一轮的“校验通过”。"""
    t0 = time.time()
    mark = len(serial_text(serial))
    while time.time() - t0 < timeout:
        txt = serial_text(serial)[mark:]
        for n in needles:
            if n in txt:
                return n, time.time() - t0
        time.sleep(2)
    return None, time.time() - t0


def console_stage():
    shutil.copyfile(DISK_SRC, DISK)
    p, serial = start("dl-console")
    try:
        if not T.wait_prompt(serial, timeout=240):
            print("没有等到 shell")
            return
        m = T.Mon(PORT)
        time.sleep(1)
        typ(m, "account server 10.0.2.2:8081\n"); time.sleep(3)
        typ(m, "ls /mnt\n"); time.sleep(2)

        typ(m, "update\n")
        n, t = wait_any(serial, ["0.1.8", "检查失败"], 90)
        print("update 查版本:", n, t)
        m.shot("dl-check")

        t0 = time.time()
        typ(m, "update -d\n")
        n, t = wait_any(serial, ["SHA256 校验通过", "下载失败"], 420)
        print("第一次下载:", n, round(time.time() - t0, 1), "s")
        m.shot("dl-console")

        t0 = time.time()
        typ(m, "update -d\n")
        n, t = wait_any(serial, ["SHA256 校验通过", "下载失败"], 420)
        print("第二次下载(覆盖):", n, round(time.time() - t0, 1), "s")
        m.shot("dl-again")

        typ(m, "ls /mnt\n"); time.sleep(2)
        m.shot("dl-ls")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
    print("--- 串口尾部 ---")
    print(serial_text(serial)[-2500:])


def ui_stage():
    shutil.copyfile(DISK_SRC, DISK)
    p, serial = start("dl-ui")
    try:
        if not T.wait_prompt(serial, timeout=240):
            print("没有等到 shell")
            return
        m = T.Mon(PORT)
        time.sleep(1)
        typ(m, "account server 10.0.2.2:8081\n"); time.sleep(3)

        typ(m, "settings\n"); time.sleep(5)
        m.key("6"); time.sleep(2)                 # 账户页
        for _ in range(3):
            m.key("down"); time.sleep(0.3)        # 移到「检查更新」
        m.key("ret"); time.sleep(45)              # 查服务器 (slirp 慢)
        m.shot("dl-ui-found")                     # 「发现新版本 0.1.8」
        m.key("ret"); time.sleep(5)               # 点「下载」
        m.shot("dl-ui-progress")                  # 进度条
        time.sleep(80)
        m.shot("dl-ui-progress2")
        time.sleep(70)
        m.shot("dl-ui-done")
        m.key("ret"); time.sleep(2)
        m.shot("dl-ui-back")
        m.key("esc"); time.sleep(2)
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
    print("--- 串口尾部 ---")
    print(serial_text(serial)[-2500:])


if __name__ == "__main__":
    stage = sys.argv[1] if len(sys.argv) > 1 else "console"
    {"console": console_stage, "ui": ui_stage}[stage]()
