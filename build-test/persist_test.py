#!/usr/bin/env python3
"""persist_test.py — 持久化安装闭环: ext2 盘上 pkg install -> 重启 -> 仍在并能运行"""
import os, subprocess, sys, time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

QEMU = T.QEMU
ISO = os.path.join(BASE, "wjzos-0.1.17.iso")
DISK = os.path.join(BASE, "persist2.img")
SERIAL = os.path.join(BASE, "persist2-serial.log")
PORT = 4921
KEYS = {" ": "spc", "-": "minus", "/": "slash", ".": "dot", ":": "shift-semicolon",
        "_": "shift-minus", "=": "equal", ",": "comma", "\n": "ret"}


def typ(m, text, per=0.12):
    for ch in text:
        m.key(KEYS.get(ch, ch), per)


def boot(round_tag, fn):
    if os.path.exists(SERIAL):
        os.remove(SERIAL)
    args = [QEMU, "-cdrom", ISO, "-m", "512", "-display", "none", "-vga", "std",
            "-serial", "file:" + SERIAL, "-no-shutdown",
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
            "-drive", "file=%s,format=raw,if=virtio" % DISK,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT]
    p = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
    try:
        # 先等内核走到桌面阶段，再按 3+回车退出桌面进 shell
        t0 = time.time(); ready = False
        while time.time() - t0 < 180:
            txt = open(SERIAL, "r", errors="replace").read() if os.path.exists(SERIAL) else ""
            if "start_mode=" in txt or "当前 a" in txt:
                ready = True; break
            time.sleep(0.5)
        assert ready, "内核没有启动起来"
        time.sleep(2.0)
        m = T.Mon(PORT)
        time.sleep(0.8)
        m.key("3", 0.2); m.key("ret", 0.2)
        t0 = time.time(); prompt = False
        while time.time() - t0 < 20:
            txt = open(SERIAL, "r", errors="replace").read()
            if "wjz@os" in txt:
                prompt = True; break
            time.sleep(0.5)
        assert prompt, "退出桌面后没有到 shell"
        time.sleep(0.6)
        fn(m, round_tag)
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
    time.sleep(1.0)
    return open(SERIAL, "r", errors="replace").read()


def r1(m, tag):
    typ(m, "blk\n"); time.sleep(2.0)
    typ(m, "pkg install sysinfo\n"); time.sleep(7.0)
    m.shot(tag + "-install")
    typ(m, "pkg installed\n"); time.sleep(2.0)
    m.shot(tag + "-installed")


def r2(m, tag):
    typ(m, "blk\n"); time.sleep(2.0)
    typ(m, "pkg installed\n"); time.sleep(2.0)
    typ(m, "pkg run sysinfo\n"); time.sleep(8.0)
    m.shot(tag + "-after-reboot")


def main():
    subprocess.run([sys.executable, os.path.join(BASE, "mkext2.py"), DISK], check=True)
    log1 = boot("persist-r1", r1)
    log2 = boot("persist-r2", r2)
    i1 = log1.find("pkg install sysinfo")
    print("=== round1 ===\n" + log1[i1:i1 + 700] if i1 >= 0 else log1[-1200:])
    i2 = log2.find("pkg installed")
    print("=== round2 ===\n" + log2[i2:i2 + 900] if i2 >= 0 else log2[-1200:])
    ok1 = "/mnt/apps/sysinfo.elf" in log1
    ok2 = ("/mnt/apps:" in log2 and "sysinfo.elf" in log2
           and "我是从磁盘装进来的程序" in log2)
    ok3 = "WJZOS 0.1.17" in log2
    print("RESULT", {"installed_to_disk": ok1, "persisted_after_reboot": ok2, "version_0.1.17": ok3})


if __name__ == "__main__":
    main()