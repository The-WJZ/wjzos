#!/usr/bin/env python3
"""mouse_test2.py — 0.1.19 鼠标全键测试: 移动/左键/右键菜单/中键/滚轮 (usb-tablet + QMP)"""
import os, socket, subprocess, time, json, struct, zlib

BASE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO = os.path.join(BASE, "wjzos-mouse-test.iso")
LOG = os.path.join(BASE, "mouse-test2.log")
PORT = 4606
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
            time.sleep(0.5)
        def btn(button, down, pause=0.3):
            q({"execute": "input-send-event", "arguments": {"events": [
                {"type": "btn", "data": {"down": down, "button": button}}]}})
            time.sleep(pause)
        def click(x, y, button="left", pause=0.8):
            move(x, y); btn(button, True, 0.25); btn(button, False, pause)
        def cap(name):
            q({"execute": "screendump", "arguments": {"filename": os.path.join(BASE, name + ".ppm")}})
            time.sleep(0.8); png_from_ppm(os.path.join(BASE, name + ".ppm"), os.path.join(BASE, name + ".png"))

        # 1) 移动: Y 不应再翻转
        move(120, 300); cap("m2-move-a")
        move(900, 500); cap("m2-move-b")
        # 2) 左键点顶部「文件」菜单; 点空白关闭
        click(140, 16, "left", 1.0); cap("m2-left-menu")
        click(900, 650, "left", 0.8)
        # 点「WJZOS」菜单第一项「关于本机」打开窗口
        click(55, 16, "left", 1.0); cap("m2-wjz-menu")
        move(110, 44); time.sleep(0.5); cap("m2-menu-hover")
        click(110, 44, "left", 1.0); cap("m2-about")
        # 3) 左键点窗口外关闭
        click(900, 650, "left", 1.0); cap("m2-about-closed")
        # 4) 右键空白: 打开右键菜单
        click(500, 400, "right", 1.0); cap("m2-right-menu")
        # hover 第 5 项「关于本机」(ctx x≈496,y≈396; idx4 y=519..546)
        move(550, 532); time.sleep(0.6); cap("m2-right-hover")
        click(550, 532, "left", 1.0); cap("m2-ctx-about")
        # 5) 中键窗口内部: 关闭窗口
        click(512, 320, "middle", 1.0); cap("m2-mid-close")
        # 6) 中键空白: 切换选中应用 (Dock 高亮移动)
        click(512, 400, "middle", 1.0); cap("m2-mid-blank")
        # 7) 滚轮: usb-tablet 可能不支持, 记录截图
        q({"execute": "input-send-event", "arguments": {"events": [
            {"type": "rel", "data": {"axis": "wheel", "value": -1}}]}})
        time.sleep(0.8); cap("m2-wheel")
        print("serial tail:\n" + open(LOG, errors="replace").read()[-600:])
        q({"execute": "quit"})
    finally:
        try: p.wait(timeout=5)
        except subprocess.TimeoutExpired: p.kill()


if __name__ == "__main__":
    main()