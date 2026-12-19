"""uefimem.py — 在 OVMF 下按不同内存大小启动 ISO, 看内核能否跑到提示符
用法: python uefimem.py <iso> 16 32 64 128
"""
import subprocess, time, os, sys, shutil, struct, zlib, socket, json

HERE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
CODE = r"E:\toolchain\msys64\clang64\share\qemu\edk2-x86_64-code.fd"
VARS_T = r"E:\toolchain\msys64\clang64\share\qemu\edk2-i386-vars.fd"
PORT = 4612

def cap(f, name):
    ppm = os.path.join(HERE, name + ".ppm")
    if os.path.exists(ppm): os.remove(ppm)
    f.write(json.dumps({"execute": "screendump", "arguments": {"filename": ppm}}) + "\n"); f.flush(); f.readline(); time.sleep(0.8)
    if not os.path.exists(ppm): return
    d = open(ppm, "rb").read(); os.remove(ppm)
    i = 0; toks = []
    while len(toks) < 4:
        while d[i:i+1].isspace(): i += 1
        j = i
        while not d[j:j+1].isspace(): j += 1
        toks.append(d[i:j]); i = j
    i += 1; w, h = int(toks[1]), int(toks[2]); px = d[i:]
    rows = b''.join(b'\x00' + px[y*w*3:(y+1)*w*3] for y in range(h))
    ch = lambda t, dat: struct.pack('>I', len(dat)) + t + dat + struct.pack('>I', zlib.crc32(t + dat) & 0xffffffff)
    open(os.path.join(HERE, name + ".png"), "wb").write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + ch(b'IDAT', zlib.compress(rows, 6)) + ch(b'IEND', b''))
    print("   shot", name + ".png", w, h, flush=True)

iso = sys.argv[1]
for mb in sys.argv[2:]:
    tag = "uefimem" + mb
    vars_fd = os.path.join(HERE, tag + "-VARS.fd"); shutil.copyfile(VARS_T, vars_fd)
    serial = os.path.join(HERE, tag + "-serial.log"); dbg = os.path.join(HERE, tag + "-ovmf.log")
    for p in (serial, dbg):
        if os.path.exists(p): os.remove(p)
    p = subprocess.Popen([QEMU, "-M", "q35,usb=on", "-m", mb,
        "-drive", "if=pflash,format=raw,readonly=on,file=" + CODE,
        "-drive", "if=pflash,format=raw,file=" + vars_fd,
        "-cdrom", iso, "-device", "usb-kbd", "-device", "usb-tablet",
        "-vga", "std", "-display", "none", "-serial", "file:" + serial,
        "-debugcon", "file:" + dbg, "-global", "isa-debugcon.iobase=0x402",
        "-net", "none", "-no-reboot", "-qmp", "tcp:127.0.0.1:%d,server,nowait" % PORT],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    t0 = time.time(); ok = False; f = None
    time.sleep(1.5)
    try:
        s = socket.create_connection(("127.0.0.1", PORT), 5); f = s.makefile("rw"); f.readline()
        f.write(json.dumps({"execute": "qmp_capabilities"}) + "\n"); f.flush(); f.readline()
    except OSError:
        pass
    while time.time() - t0 < 150:
        try: txt = open(serial, errors="replace").read()
        except OSError: txt = ""
        if "wjz@os:" in txt: ok = True; break
        time.sleep(1)
    el = time.time() - t0
    mem = [l for l in txt.splitlines() if "内存:" in l]
    print("%4s MB -> %s  %.0fs  %s" % (mb, "OK" if ok else "FAIL", el, mem[0] if mem else ""), flush=True)
    if f: cap(f, tag)
    p.kill()
    try:
        dl = open(dbg, errors="replace").read().splitlines()
        tail = [l for l in dl if ('[Bds]' in l or 'Error' in l or 'error' in l or 'FAIL' in l) and 'InstallProtocolInterface' not in l]
        print("   ovmf:", " | ".join(tail[-4:])[:400], flush=True)
    except OSError:
        pass
