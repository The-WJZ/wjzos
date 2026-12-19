import socket, subprocess, time, os, struct, zlib

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
PORT = 5650
LOG = r"E:\wjzos\build-test\g3.log"
SHOT = r"E:\wjzos\build-test\g3.ppm"

for f in (LOG, SHOT):
    try: os.remove(f)
    except OSError: pass

p = subprocess.Popen([QEMU, "-M", "q35,usb=on", "-m", "512",
                      "-cdrom", r"E:\wjzos\build-test\wjzos-initrd.iso",
                      "-device", "ahci,id=ahci",
                      "-drive", r"file=E:\wjzos\build-test\disk64.img,format=raw,if=none,id=d0",
                      "-device", "ide-hd,drive=d0,bus=ahci.0",
                      "-display", "none", "-vga", "std",
                      "-serial", "file:" + LOG,
                      "-monitor", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT,
                      "-no-reboot"],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(12)

s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
s.settimeout(1.5)
time.sleep(0.3)
s.sendall(("screendump %s\n" % SHOT).encode())
time.sleep(2)
s.close()
time.sleep(1)
print("serial bytes:", os.path.getsize(LOG) if os.path.exists(LOG) else "none")
print("shot:", os.path.exists(SHOT), os.path.getsize(SHOT) if os.path.exists(SHOT) else 0)

if os.path.exists(SHOT):
    d = open(SHOT, "rb").read()
    parts = d.split(b'\n', 3)
    w = int(parts[1].split()[0]); h = int(parts[1].split()[1]); raw = parts[3]
    rows = b''.join(b'\x00' + raw[y*w*3:(y+1)*w*3] for y in range(h))
    def chunk(t, data):
        c = t + data
        return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)
    out = SHOT[:-4] + ".png"
    open(out, "wb").write(b'\x89PNG\r\n\x1a\n' +
        chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b''))
    print("png:", out)
p.kill()
