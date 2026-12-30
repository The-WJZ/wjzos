#!/usr/bin/env python3
"""mouse_rel_test.py — 相对鼠标测试: usb-mouse 或默认 PS/2, 验证移动/左键/右键/中键/滚轮"""
import os, socket, subprocess, sys, time, json, struct, zlib

BASE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO = os.path.join(BASE, "wjzos-0.1.19.iso")
MODE = sys.argv[1] if len(sys.argv) > 1 else "usb"
PORT = 4607 if MODE == "usb" else 4608
LOG = os.path.join(BASE, "mouse-rel-%s.log" % MODE)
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
    args = [QEMU, "-M", "q35,usb=on", "-m", "512", "-cdrom", ISO, "-device", "usb-kbd"]
    if MODE == "usb":
        args += ["-device", "usb-mouse"]
    args += ["-vga", "std", "-serial", "file:" + LOG, "-no-reboot",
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
        def rel(dx, dy, dz=0):
            ev = []
            if dx: ev.append({"type": "rel", "data": {"axis": "x", "value": dx}})
            if dy: ev.append({"type": "rel", "data": {"axis": "y", "value": dy}})
            if dz:
                b = "wheel-up" if dz > 0 else "wheel-down"
                ev.append({"type": "btn", "data": {"down": True, "button": b}})
                ev.append({"type": "btn", "data": {"down": False, "button": b}})
            if ev:
                r = q({"execute": "input-send-event", "arguments": {"events": ev}})
                if "error" in r: print("QMP ERR", r, flush=True)
            time.sleep(0.5)
        def btn(button, down, pause=0.3):
            q({"execute": "input-send-event", "arguments": {"events": [
                {"type": "btn", "data": {"down": down, "button": button}}]}})
            time.sleep(pause)
        def click(button="left", pause=0.8):
            btn(button, True, 0.25); btn(button, False, pause)
        def cap(name):
            q({"execute": "screendump", "arguments": {"filename": os.path.join(BASE, name + ".ppm")}})
            time.sleep(0.8); png_from_ppm(os.path.join(BASE, name + ".ppm"), os.path.join(BASE, name + ".png"))

        pre = "mr-%s-" % MODE
        cap(pre + "start")
        # 移动到左上附近 (相对从屏幕中心出发)
        rel(-400, -330); cap(pre + "move-a")
        rel(700, 200); cap(pre + "move-b")
        # 回空白点右键
        rel(-300, 100); click("right", 1.0); cap(pre + "right")
        # 右键菜单里移动一下并滚轮 (应高亮上下移动)
        rel(50, 20); time.sleep(0.4); cap(pre + "right-hover")
        rel(0, 0, -1); time.sleep(0.6); cap(pre + "wheel-in-menu")
        # 左键点空白关闭右键菜单
        rel(-300, 100); click("left", 0.8)
        # 桌面滚轮: 应切换选中应用
        rel(0, 0, -1); time.sleep(0.8); cap(pre + "wheel-desktop")
        # 中键空白: 再切换一次
        click("middle", 0.9); cap(pre + "mid-blank")
        # 中键点桌面图标 (应用商店 x≈956,y≈80) 会卡 HTTP, 改用左键右键测试即可
        print("serial tail:\n" + open(LOG, errors="replace").read()[-300:])
        q({"execute": "quit"})
    finally:
        try: p.wait(timeout=5)
        except subprocess.TimeoutExpired: p.kill()


if __name__ == "__main__":
    main()