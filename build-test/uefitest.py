"""uefitest.py — 用 OVMF 在 UEFI 模式下启动 ISO, 分阶段抓屏
用法: python uefitest.py <iso> <tag> [memory_mb] [shots...]
产物: build-test/<tag>-<N>s.png, <tag>-serial.log, <tag>-ovmf.log
"""
import subprocess, time, os, sys, shutil, struct, zlib, socket, json

HERE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
CODE = r"E:\toolchain\msys64\clang64\share\qemu\edk2-x86_64-code.fd"
VARS_T = r"E:\toolchain\msys64\clang64\share\qemu\edk2-i386-vars.fd"
PORT = 4610

iso = sys.argv[1]; tag = sys.argv[2]
mb = sys.argv[3] if len(sys.argv) > 3 else "256"
shots = [float(x) for x in sys.argv[4:]] or [6, 15, 30]
# 环境变量 BOOT_MODE: cd (默认, 当光盘) | disk (当裸硬盘 = 模拟 dd 到 U 盘) | usb (USB 存储设备)
mode = os.environ.get("BOOT_MODE", "cd")

vars_fd = os.path.join(HERE, tag + "-OVMF_VARS.fd")
shutil.copyfile(VARS_T, vars_fd)
serial = os.path.join(HERE, tag + "-serial.log"); dbg = os.path.join(HERE, tag + "-ovmf.log")
for f in (serial, dbg):
    if os.path.exists(f): os.remove(f)

if mode == "disk":
    boot = ["-drive", "file=%s,format=raw,if=ide,index=0,media=disk" % iso]
elif mode == "usb":
    boot = ["-drive", "if=none,id=stick,file=%s,format=raw" % iso,
            "-device", "usb-storage,drive=stick,removable=off,bootindex=0"]
else:
    boot = ["-cdrom", iso]
print("BOOT_MODE =", mode, flush=True)

p = subprocess.Popen([QEMU, "-M", "q35,usb=on", "-m", mb,
    "-drive", "if=pflash,format=raw,readonly=on,file=" + CODE,
    "-drive", "if=pflash,format=raw,file=" + vars_fd,
    *boot, "-device", "usb-kbd", "-device", "usb-tablet",
    "-vga", "std", "-display", "none",
    "-serial", "file:" + serial,
    "-debugcon", "file:" + dbg, "-global", "isa-debugcon.iobase=0x402",
    "-net", "none", "-no-reboot",
    "-qmp", "tcp:127.0.0.1:%d,server,nowait" % PORT],
    stdout=subprocess.DEVNULL, stderr=open(os.path.join(HERE, tag + "-qemu-err.log"), "w"))

t0 = time.time()
time.sleep(1.5)
try:
    s = socket.create_connection(("127.0.0.1", PORT), 5); f = s.makefile("rw"); f.readline()
except OSError as e:
    p.kill()
    print("QEMU failed:", e)
    print(open(os.path.join(HERE, tag + "-qemu-err.log"), errors="replace").read()[-1500:])
    sys.exit(1)
def q(o):
    f.write(json.dumps(o) + "\n"); f.flush(); return f.readline()
q({"execute": "qmp_capabilities"})

def cap(name):
    ppm = os.path.join(HERE, name + ".ppm")
    if os.path.exists(ppm): os.remove(ppm)
    q({"execute": "screendump", "arguments": {"filename": ppm}}); time.sleep(0.8)
    if not os.path.exists(ppm): print("!! no ppm", name); return
    d = open(ppm, "rb").read()
    for _ in range(5):            # Defender 实时扫描时可能短暂锁住文件
        try: os.remove(ppm); break
        except OSError: time.sleep(0.5)
    i = 0; toks = []
    while len(toks) < 4:
        while d[i:i+1].isspace(): i += 1
        j = i
        while not d[j:j+1].isspace(): j += 1
        toks.append(d[i:j]); i = j
    i += 1; w, h = int(toks[1]), int(toks[2]); px = d[i:]
    rows = b''.join(b'\x00' + px[y*w*3:(y+1)*w*3] for y in range(h))
    ch = lambda t, dat: struct.pack('>I', len(dat)) + t + dat + struct.pack('>I', zlib.crc32(t + dat) & 0xffffffff)
    png = os.path.join(HERE, name + ".png")
    open(png, "wb").write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + ch(b'IDAT', zlib.compress(rows, 6)) + ch(b'IEND', b''))
    print("shot", png, w, h, "%.1fs" % (time.time() - t0), flush=True)

prev = 0
for t in shots:
    time.sleep(max(0, t - (time.time() - t0)))
    cap("%s-%gs" % (tag, int(t)))
p.kill()

def tail(path, n=25):
    try:
        lines = open(path, errors="replace").read().splitlines()
    except OSError:
        return ["<missing>"]
    return lines[-n:]

print("--- serial tail ---"); print("\n".join(tail(serial)))
print("--- ovmf debug tail ---"); print("\n".join(tail(dbg, 40)))
