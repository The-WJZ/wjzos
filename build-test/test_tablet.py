#!/usr/bin/env python3
"""test_tablet.py — usb-tablet 绝对指针: touch_abs=1 跟手, =0 变相对
用法: python test_tablet.py [abs|rel]
"""
import os, sys, time, shutil
sys.path.insert(0, r"E:\wjzos\build-test")
import test_settings as T

MODE = sys.argv[1] if len(sys.argv) > 1 else "abs"
DISK = os.path.join(T.BASE, "testdisk.ext2")
RUN = os.path.join(T.BASE, "tablet_disk.ext2")
PORT = 5573 if MODE == "abs" else 5574


def find_cursor(raw, w, h):
    sw, sh = w + 1, h + 1
    pw = [0] * (sw * sh)
    pb = [0] * (sw * sh)
    for y in range(h):
        rw = rb = 0
        off = y * w
        prev = y * sw
        cur = (y + 1) * sw
        for x in range(w):
            p = raw[(off + x) * 3:(off + x) * 3 + 3]
            s = p[0] + p[1] + p[2]
            rw += 1 if s >= 720 else 0
            rb += 1 if s <= 40 else 0
            pw[cur + x + 1] = pw[prev + x + 1] + rw
            pb[cur + x + 1] = pb[prev + x + 1] + rb

    def area(ps, x0, y0, x1, y1):
        return ps[y1 * sw + x1] - ps[y0 * sw + x1] - ps[y1 * sw + x0] + ps[y0 * sw + x0]

    best = None
    for y in range(0, h - 14):
        for x in range(0, w - 14):
            white = area(pw, x, y, x + 14, y + 14)
            if white < 70:
                continue
            black = area(pb, x, y, x + 14, y + 14)
            if black < 15:
                continue
            sc = white + black
            if best is None or sc > best[0]:
                best = (sc, x + 7, y + 7)
    return (best[1], best[2]) if best else None


def shot_cursor(m, name):
    ppm = os.path.join(T.BASE, name + ".ppm")
    if os.path.exists(ppm):
        os.remove(ppm)
    m.cmd("screendump " + ppm.replace("\\", "/"), wait=1.5)
    time.sleep(1.0)
    with open(ppm, "rb") as f:
        data = f.read()
    os.remove(ppm)
    parts = data.split(b"\n", 3)
    w, h = [int(v) for v in parts[1].split()]
    return find_cursor(parts[3], w, h)


def main():
    shutil.copyfile(DISK, RUN)
    ser = os.path.join(T.BASE, "tablet-%s-serial.log" % MODE)
    if os.path.exists(ser):
        os.remove(ser)
    args = [T.QEMU, "-cdrom", T.ISO, "-m", "1G", "-display", "none", "-vga", "std",
            "-device", "piix3-usb-uhci", "-device", "usb-tablet",
            "-drive", "id=disk0,file=" + RUN.replace("\\", "/") + ",format=raw,if=virtio",
            "-serial", "file:" + ser,
            "-monitor", "tcp:127.0.0.1:%d,server,nowait" % PORT, "-no-reboot"]
    p = T.subprocess.Popen(args, cwd=T.BASE, stdout=T.subprocess.DEVNULL,
                           stderr=T.subprocess.DEVNULL)
    try:
        if not T.wait_prompt(ser):
            print("没起来")
            return 2
        m = T.Mon(PORT)
        time.sleep(1.5)
        m.type("settings\n"); time.sleep(6)

        if MODE == "rel":
            m.key("4"); time.sleep(2)          # 输入页
            m.key("down"); time.sleep(1.5)     # 选到「触控绝对坐标」
            m.key("ret"); time.sleep(4)        # 关掉 -> 0, 写 /mnt
            m.shot("tablet-touch-off")

        print("光标(点击前):", shot_cursor(m, "tablet-before"))
        m.cmd("mouse_set 1 200 200", 0.6)
        time.sleep(2.5)
        print("光标(mouse_set 200,200 后):", shot_cursor(m, "tablet-after"))
        m.cmd("mouse_button 1", 0.3)
        m.cmd("mouse_button 0", 0.4)
        time.sleep(3)
        m.shot("tablet-click")
        m.key("esc"); time.sleep(2)
        m.cmd("quit", 0.2)
    finally:
        try:
            p.wait(timeout=10)
        except T.subprocess.TimeoutExpired:
            p.kill()
    print(open(ser, "rb").read()[-900:].decode("utf-8", "replace"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
