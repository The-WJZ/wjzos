import socket, subprocess, time, os, json, struct, zlib

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO  = r"E:\wjzos\build-test\wjzos-initrd.iso"
LOG  = r"E:\wjzos\build-test\z-serial.log"
PORT = 5640
OUT  = r"E:\wjzos\build-test"

for f in (LOG,):
    try: os.remove(f)
    except OSError: pass

p = subprocess.Popen([QEMU, "-M", "q35,usb=on", "-m", "512",
                      "-cdrom", ISO, "-device", "usb-kbd", "-device", "usb-tablet",
                      "-display", "none", "-vga", "std",
                      "-serial", "file:" + LOG,
                      "-qmp", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT,
                      "-no-reboot"],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

def readlog():
    try:
        return open(LOG, "r", errors="replace").read()
    except OSError:
        return ""

t0 = time.time()
while time.time() - t0 < 90:
    if "wjz@os:" in readlog():
        print("booted in %.1fs" % (time.time() - t0))
        break
    time.sleep(1)

s = socket.create_connection(("127.0.0.1", PORT), timeout=10)
s.settimeout(10)
f = s.makefile("rwb")

def send(o):
    f.write((json.dumps(o) + "\n").encode()); f.flush()
    while True:
        line = f.readline().decode(errors="replace").strip()
        if not line:
            return None
        if '"return"' in line or '"error"' in line:
            return line

send({"execute": "qmp_capabilities"})

def absmove(x, y):
    send({"execute": "input-send-event", "arguments": {"events": [
        {"type": "abs", "data": {"axis": "x", "value": x}},
        {"type": "abs", "data": {"axis": "y", "value": y}}]}})

def grab(name):
    path = os.path.join(OUT, name)
    if os.path.exists(path): os.remove(path)
    send({"execute": "screendump", "arguments": {"filename": path}})
    time.sleep(0.8)
    return path

def ppm2png(src, dst):
    d = open(src, "rb").read()
    parts = d.split(b'\n', 3)
    w = int(parts[1].split()[0]); h = int(parts[1].split()[1]); raw = parts[3]
    rows = b''.join(b'\x00' + raw[y*w*3:(y+1)*w*3] for y in range(h))
    def chunk(t, data):
        c = t + data
        return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)
    open(dst, 'wb').write(b'\x89PNG\r\n\x1a\n' +
        chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b''))

# 注入"接近顶部"的绝对坐标
absmove(16384, 3000)
time.sleep(1.2)
a = grab("z-top.ppm")
absmove(16384, 29000)
time.sleep(1.2)
b = grab("z-bottom.ppm")

p.kill()
for n in (a, b):
    ppm2png(n, n[:-4] + ".png")
    print("png:", n[:-4] + ".png")

for line in readlog().splitlines():
    if "触控映射" in line or "绝对指针报告" in line:
        print(line)
