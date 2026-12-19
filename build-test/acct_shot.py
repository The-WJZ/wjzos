import socket, subprocess, time, os, struct, zlib

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO = r"E:\wjzos\build-test\wjzos-initrd.iso"
LOG = r"E:\wjzos\build-test\acct-serial.log"
PORT = 5682
OUT = r"E:\wjzos\build-test"

try:
    os.remove(LOG)
except OSError:
    pass

p = subprocess.Popen([QEMU, "-M", "q35,usb=on", "-m", "512", "-cdrom", ISO,
                      "-device", "usb-kbd", "-device", "usb-tablet",
                      "-display", "none", "-vga", "std",
                      "-serial", "file:" + LOG,
                      "-monitor", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT,
                      "-no-reboot"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

def readlog():
    try:
        return open(LOG, "r", errors="replace").read()
    except OSError:
        return ""

t0 = time.time()
while time.time() - t0 < 120:
    if "wjz@os:" in readlog():
        break
    time.sleep(1)
print("boot %.1fs" % (time.time() - t0))

s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
s.settimeout(0.5)

def key(k, pause=0.12):
    s.sendall(("sendkey %s\n" % k).encode())
    time.sleep(pause)

time.sleep(2)
for ch in "settings":
    key(ch)
key("ret", 0.8)
time.sleep(2)
key("6", 2.0)

shot = os.path.join(OUT, "acct-page.ppm")
if os.path.exists(shot):
    os.remove(shot)
s.sendall(("screendump %s\n" % shot).encode())
time.sleep(2)
s.close()
p.kill()

if os.path.exists(shot):
    d = open(shot, "rb").read()
    parts = d.split(b'\n', 3)
    w = int(parts[1].split()[0]); h = int(parts[1].split()[1]); raw = parts[3]
    rows = b''.join(b'\x00' + raw[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, data):
        c = t + data
        return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)
    png = shot[:-4] + ".png"
    open(png, "wb").write(b'\x89PNG\r\n\x1a\n' +
        chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b''))
    print("png:", png)
else:
    print("no shot")
