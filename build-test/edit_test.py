#!/usr/bin/env python3
"""edit_test.py — 验证 write / edit 命令: ramfs 脚本写入 + python 执行 + /mnt 持久化"""
import os, subprocess, sys, time

BASE = r"E:\wjzos\build-test"
sys.path.insert(0, BASE)
import test_settings as T

QEMU = T.QEMU
ISO = os.path.join(BASE, "wjzos-0.1.18.iso")
DISK = os.path.join(BASE, "edit-disk.img")
SERIAL = os.path.join(BASE, "edit-serial.log")
PORT = 5021
KEYS = {" ": "spc", "-": "minus", "/": "slash", ".": "dot", ":": "shift-semicolon",
        "_": "shift-minus", "=": "equal", ",": "comma", "\n": "ret",
        "(": "shift-9", ")": "shift-0", "+": "shift-equal", "*": "shift-8",
        "'": "apostrophe", '"': "shift-apostrophe"}


def typ(m, text, per=0.10):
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
    typ(m, "write /hello.txt hello wjzos\n"); time.sleep(1.5)
    typ(m, "cat /hello.txt\n"); time.sleep(1.5)
    typ(m, "edit /calc.py\n"); time.sleep(1.5)
    for line in ["x = 20", "y = 22", "print(x + y)", "."]:
        typ(m, line + "\n"); time.sleep(0.6)
    time.sleep(1.0)
    typ(m, "cat /calc.py\n"); time.sleep(1.5)
    typ(m, "python /calc.py\n"); time.sleep(3.0)
    typ(m, "write /mnt/motd.txt persistent from edit test\n"); time.sleep(1.5)
    m.shot(tag)


def r2(m, tag):
    typ(m, "cat /mnt/motd.txt\n"); time.sleep(2.0)
    m.shot(tag)


def main():
    subprocess.run([sys.executable, os.path.join(BASE, "mkext2.py"), DISK], check=True)
    log1 = boot("edit-r1", r1)
    log2 = boot("edit-r2", r2)
    i = log1.find("write /hello.txt")
    print("=== round1 ===\n" + (log1[i:i + 1100] if i >= 0 else log1[-1200:]))
    j = log2.find("cat /mnt/motd.txt")
    print("=== round2 ===\n" + (log2[j:j + 400] if j >= 0 else log2[-600:]))
    ok = {
        "write_cat": "hello wjzos" in log1,
        "edit_saved": "已写入 /calc.py" in log1,
        "python_ran": "42" in log1,
        "ext2_written": "/mnt/motd.txt" in log1,
        "persisted_after_boot": "persistent from edit test" in log2,
        "version_0.1.18": "0.1.18" in log2,
    }
    print("RESULT", ok)
    return 0 if all(ok.values()) else 1


if __name__ == "__main__":
    sys.exit(main())