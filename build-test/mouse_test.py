#!/usr/bin/env python3
"""mouse_test.py — 0.1.18 桌面鼠标移动 / 左键测试 (usb-tablet + QMP)"""
import os, socket, subprocess, time, json, struct, zlib

BASE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO = os.path.join(BASE, "wjzos-0.1.18.iso")
LOG = os.path.join(BASE, "mouse-test.log")
PORT = 4605
W, H = 1024, 768


def png_from_ppm(ppm, png):
    d = open(ppm, "rb").read()
    i = 0; toks = []
    while len(toks) < 4:
        while d[i:i+1].isspace(): i += 1
        j = i
        while not d[j:j+1].isspace(): j += 1
        toks.append(d[i:j]); i = j
    i += 1; w, h = int(toks[1]), int(toks[2]); px = d[i:]
    rows = b''.join(b'\x00' + px[y*w*3:(y+1)*w*3] for y in range(h))
    ch = lambda t, dat: struct.pack('>I', len(dat)) + t + dat + struct.pack('>I', zlib.crc32(t+dat) & 0xffffffff)
    open(png, "wb").write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + ch(b'IDAT', zlib.compress(rows, 6)) + ch(b'IEND', b''))
    os.remove(ppm); print("saved", png, flush=True)


def main():
    if os.path.exists(LOG): os.remove(LOG)
    args = [QEMU, "-M", "q35,usb=on", "-m", "512", "-cdrom", ISO,
            "-device", "usb-kbd", "-device", "usb-tablet",
            "-vga", "std", "-serial", "file:" + LOG, "-no-reboot",
            "-display", "none", "-qmp", "tcp:127.0.0.1:%d,server,nowait" % PORT]
    p = subprocess.Popen(args, cwd=BASE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        t0 = time.time()
        while time.time() - t0 < 150:
            txt = open(LOG, errors="replace").read() if os.path.exists(LOG) else ""
            if "start_mode=" in txt or "当前 a" in txt: break
            time.sleep(1)
        print("booted after", round(time.time()-t0, 1), "s", flush=True)
        time.sleep(6)
        s = socket.create_connection(("127.0.0.1", PORT), 5); f = s.makefile("rw"); f.readline()
        f.write(json.dumps({"execute": "qmp_capabilities"}) + "\n"); f.flush(); f.readline()
        def q(o):
            f.write(json.dumps(o) + "\n"); f.flush(); return f.readline()
        def move(x, y):
            q({"execute": "input-send-event", "arguments": {"events": [
                {"type": "abs", "data": {"axis": "x", "value": int(x * 32767 / W)}},
                {"type": "abs", "data": {"axis": "y", "value": int(y * 32767 / H)}}]}})
            time.sleep(0.6)
        def btn(button, down, pause=0.35):
            q({"execute": "input-send-event", "arguments": {"events": [
                {"type": "btn", "data": {"down": down, "button": button}}]}})
            time.sleep(pause)
        def cap(name):
            q({"execute": "screendump", "arguments": {"filename": os.path.join(BASE, name + ".ppm")}})
            time.sleep(0.8); png_from_ppm(os.path.join(BASE, name + ".ppm"), os.path.join(BASE, name + ".png"))
        move(120, 300); cap("mouse-move-a")
        move(900, 500); cap("mouse-move-b")
        move(126, 16); btn("left", True); btn("left", False, 0.8); cap("mouse-left-menu")
        # 右键点桌面空白，看是否产生任何变化/事件
        move(512, 400); btn("right", True); btn("right", False, 0.8); cap("mouse-right-blank")
        # 中键
        btn("middle", True); btn("middle", False, 0.8); cap("mouse-middle-blank")
        print("serial tail:\n" + open(LOG, errors="replace").read()[-500:])
        q({"execute": "quit"})
    finally:
        try: p.wait(timeout=5)
        except subprocess.TimeoutExpired: p.kill()


if __name__ == "__main__":
    main()