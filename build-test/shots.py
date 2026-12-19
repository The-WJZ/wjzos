import socket, subprocess, time, os, struct, zlib, sys

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO  = r"E:\wjzos\build-test\wjzos-initrd.iso"
LOG  = r"E:\wjzos\build-test\shots-serial.log"
PORT = 5691
OUT  = r"E:\wjzos\build-test\shots"

os.makedirs(OUT, exist_ok=True)
try: os.remove(LOG)
except OSError: pass

args = [QEMU, "-M", "q35,usb=on", "-m", "512", "-cdrom", ISO,
        "-device", "usb-kbd", "-device", "usb-tablet",
        "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
        "-display", "none", "-vga", "std",
        "-serial", "file:" + LOG,
        "-monitor", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT,
        "-no-reboot"]
p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

def readlog():
    try: return open(LOG, "r", errors="replace").read()
    except OSError: return ""

t0 = time.time()
while time.time() - t0 < 150:
    if "wjz@os:" in readlog():
        break
    time.sleep(1)
boot = time.time() - t0
print("boot %.1fs" % boot)
time.sleep(3)

s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
s.settimeout(0.6)

MAP = {".": "dot", ":": "shift-semicolon", "/": "slash", "-": "minus",
       "_": "shift-minus", " ": "spc"}

def key(k, pause=0.10):
    s.sendall(("sendkey %s\n" % k).encode())
    time.sleep(pause)

def typ(text, pause=0.16):
    for ch in text:
        key(MAP.get(ch, ch), pause)

def shot(name):
    ppm = os.path.join(OUT, name + ".ppm")
    if os.path.exists(ppm): os.remove(ppm)
    s.sendall(("screendump %s\n" % ppm).encode())
    time.sleep(2.0)
    if not os.path.exists(ppm):
        print("!! no ppm", name); return
    d = open(ppm, "rb").read()
    hdr = d.split(b'\n', 3)
    w, h = int(hdr[1].split()[0]), int(hdr[1].split()[1])
    raw = hdr[3]
    rows = b''.join(b'\x00' + raw[y*w*3:(y+1)*w*3] for y in range(h))
    def chunk(t, data):
        c = t + data
        return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)
    png = os.path.join(OUT, name + ".png")
    open(png, "wb").write(b'\x89PNG\r\n\x1a\n' +
        chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b''))
    os.remove(ppm)
    print("shot", png, w, h)

# 1) 启动后的主界面
shot("shot01-boot")

# 2) Shell 命令
for cmd in ("version", "info", "mem", "ls /"):
    typ(cmd); key("ret", 0.5); time.sleep(0.6)
time.sleep(1)
shot("shot02-shell")

# 3) 设置页（关于）
typ("settings"); key("ret", 1.0)
time.sleep(2.5)
key("5", 1.5)      # 5 = 关于
time.sleep(1.5)
shot("shot03-settings")

# 4) 浏览器
key("esc", 1.0)
time.sleep(1.0)
typ("net dhcp"); key("ret", 0.5)
time.sleep(4)
typ("browser http://192.168.1.221:8080/"); key("ret", 0.5)
time.sleep(12)
shot("shot04-browser")

print("--- serial tail ---")
print("\n".join([l for l in readlog().splitlines() if l.strip()][-12:]))

s.close()
p.kill()
