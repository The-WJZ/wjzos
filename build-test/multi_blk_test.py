#!/usr/bin/env python3
"""multi_blk_test.py — 0.1.18 多 virtio-blk 块盘运行时验证"""
import os, subprocess, sys, time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

ISO = os.path.join(BASE, "wjzos-0.1.18.iso")
DISK = os.path.join(BASE, "edit-disk.img")
EXTRA1 = os.path.join(BASE, "blk-extra1.img")
EXTRA2 = os.path.join(BASE, "blk-extra2.img")
SERIAL = os.path.join(BASE, "blk-serial.log")
PORT = 5022
KEYS = {" ": "spc", "-": "minus", "/": "slash", ".": "dot", ":": "shift-semicolon",
        "_": "shift-minus", "=": "equal", ",": "comma", "\n": "ret"}


def main():
    with open(EXTRA1, "wb") as f:
        f.truncate(2 * 1024 * 1024)
    with open(EXTRA2, "wb") as f:
        f.truncate(4 * 1024 * 1024)
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    args = [T.QEMU, "-cdrom", ISO, "-m", "512", "-display", "none", "-vga", "std",
            "-serial", "file:" + SERIAL, "-no-shutdown",
            "-drive", "file=%s,format=raw,if=virtio" % DISK,
            "-drive", "file=%s,format=raw,if=virtio" % EXTRA1,
            "-drive", "file=%s,format=raw,if=virtio" % EXTRA2,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT]
    p = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        t0 = time.time(); ready = False
        while time.time() - t0 < 180:
            txt = open(SERIAL, "r", errors="replace").read() if os.path.exists(SERIAL) else ""
            if "start_mode=" in txt or "当前 a" in txt:
                ready = True; break
            time.sleep(0.5)
        assert ready, "内核没启动"
        time.sleep(2.0)
        m = T.Mon(PORT); time.sleep(0.8)
        m.key("3", 0.2); m.key("ret", 0.2)
        t0 = time.time(); ok = False
        while time.time() - t0 < 20:
            if "wjz@os" in open(SERIAL, "r", errors="replace").read():
                ok = True; break
            time.sleep(0.5)
        assert ok, "没进 shell"
        time.sleep(0.6)
        for ch in "blk\n":
            m.key(KEYS.get(ch, ch), 0.1)
        time.sleep(2.0)
        m.shot("multi-blk")
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
    log = open(SERIAL, "r", errors="replace").read()
    i = log.find("设备 0:")
    print("=== blk ===\n" + (log[i:i + 500] if i >= 0 else log[-700:]))
    checks = {
        "dev0_8MB": "设备 0:" in log and "8192 KB" in log,
        "dev1_2MB": "设备 1:" in log and "2048 KB" in log,
        "dev2_4MB": "设备 2:" in log and "4096 KB" in log,
        "ext2_data": "ext2 数据盘" in log,
    }
    print("RESULT", checks)
    return 0 if all(checks.values()) else 1


if __name__ == "__main__":
    sys.exit(main())