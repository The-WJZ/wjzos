#!/usr/bin/env python3
"""mem64_test.py — 64 MB 内存（用户 UTM 当前设置）下 0.1.16 能否进桌面"""
import os, shutil, subprocess, sys, time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

VER = open(os.path.join(BASE, "version.txt"), encoding="utf-8-sig").read().strip()
IMG = os.path.join(BASE, "mem64-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
SERIAL = os.path.join(BASE, "mem64-serial.log")
PORT = 5594
for f in (SERIAL,):
    if os.path.exists(f):
        os.remove(f)

p = subprocess.Popen(
    [T.QEMU, "-M", "q35,usb=on", "-m", "64", "-display", "none",
     "-serial", "file:" + SERIAL, "-no-shutdown",
     "-drive", "file=%s,format=raw,if=virtio" % IMG,
     "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
     "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT],
    cwd=BASE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
try:
    t0 = time.time()
    ok = False
    while time.time() - t0 < 90:
        if os.path.exists(SERIAL):
            with open(SERIAL, "rb") as f:
                if b"start_mode" in f.read():
                    ok = True
                    break
        time.sleep(0.5)
    print("boot word seen:", ok, "in %.1fs" % (time.time() - t0))
    time.sleep(12)
    m = T.Mon(PORT)
    time.sleep(0.5)
    m.shot("mem64-desktop")
    print("shot done")
finally:
    try:
        p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill()
    with open(SERIAL, "rb") as f:
        log = f.read().decode("utf-8", "ignore")
    print(log[-500:])