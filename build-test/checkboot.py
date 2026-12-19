"""checkboot.py — 启动回归: 轮询串口, 出现 wjz@os 提示符就提前成功退出
用法: python checkboot.py <bios-cd|bios-disk|uefi-cd|uefi-disk> <超时秒> <tag>
产物: <tag>-boot-serial.log, 成功时 <tag>-boot.png
"""
import subprocess, sys, time, os, shutil, struct, zlib, socket, json

HERE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
CODE = r"E:\toolchain\msys64\clang64\share\qemu\edk2-x86_64-code.fd"
VARS_T = r"E:\toolchain\msys64\clang64\share\qemu\edk2-i386-vars.fd"
ISO = os.path.join(HERE, "wjzos-hybrid.iso")
PORT = 4616

mode, limit, tag = sys.argv[1], int(sys.argv[2]), sys.argv[3]
serial = os.path.join(HERE, tag + "-boot-serial.log")
if os.path.exists(serial):
    os.remove(serial)
mem = "96" if mode.startswith("bios") else "256"

args = [QEMU, "-M", "q35,usb=on", "-m", mem, "-display", "none",
        "-serial", "file:" + serial, "-net", "none", "-no-reboot",
        "-device", "usb-kbd", "-vga", "std",
        "-qmp", "tcp:127.0.0.1:%d,server,nowait" % PORT]
if mode.startswith("uefi"):
    vf = os.path.join(HERE, tag + "-VARS.fd")
    shutil.copyfile(VARS_T, vf)
    args += ["-drive", "if=pflash,format=raw,readonly=on,file=" + CODE,
             "-drive", "if=pflash,format=raw,file=" + vf,
             "-debugcon", "file:" + os.path.join(HERE, tag + "-boot-ovmf.log"),
             "-global", "isa-debugcon.iobase=0x402"]
if mode.endswith("cd"):
    args += ["-boot", "d", "-cdrom", ISO]
else:
    args += ["-boot", "c", "-drive", "file=%s,format=raw,if=ide,index=0,media=disk" % ISO]

p = subprocess.Popen(args, stdout=subprocess.DEVNULL,
                     stderr=open(os.path.join(HERE, tag + "-boot-err.log"), "w"))
t0 = time.time()
ok = False
while time.time() - t0 < limit:
    time.sleep(2)
    if p.poll() is not None:
        break
    try:
        txt = open(serial, errors="replace").read()
    except OSError:
        continue
    if "wjz@os" in txt:
        ok = True
        break
elapsed = time.time() - t0

if ok:
    time.sleep(2)
    try:
        s = socket.create_connection(("127.0.0.1", PORT), 5); f = s.makefile("rw"); f.readline()
        f.write(json.dumps({"execute": "qmp_capabilities"}) + "\n"); f.flush(); f.readline()
        ppm = os.path.join(HERE, tag + "-boot.ppm")
        if os.path.exists(ppm): os.remove(ppm)
        f.write(json.dumps({"execute": "screendump", "arguments": {"filename": ppm}}) + "\n"); f.flush()
        f.readline(); time.sleep(1.0)
        d = open(ppm, "rb").read()
        i = 0; toks = []
        while len(toks) < 4:
            while d[i:i+1].isspace(): i += 1
            j = i
            while not d[j:j+1].isspace(): j += 1
            toks.append(d[i:j]); i = j
        i += 1; w, h = int(toks[1]), int(toks[2]); px = d[i:]
        rows = b''.join(b'\x00' + px[y*w*3:(y+1)*w*3] for y in range(h))
        ch = lambda t, dat: struct.pack('>I', len(dat)) + t + dat + struct.pack('>I', zlib.crc32(t + dat) & 0xffffffff)
        open(os.path.join(HERE, tag + "-boot.png"), "wb").write(
            b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
            + ch(b'IDAT', zlib.compress(rows, 6)) + ch(b'IEND', b''))
        for _ in range(5):
            try: os.remove(ppm); break
            except OSError: time.sleep(0.5)
    except Exception as e:
        print("screenshot failed:", e, flush=True)

p.kill()
try:
    p.wait(5)
except Exception:
    pass
print("%-10s %-6s %5.1fs  mem=%sMB" % (tag, "PASS" if ok else "FAIL", elapsed, mem), flush=True)
print("  serial tail: " + " | ".join(open(serial, errors="replace").read().splitlines()[-6:]), flush=True)
sys.exit(0 if ok else 1)
