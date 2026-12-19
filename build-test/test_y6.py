import socket, subprocess, time, os, json

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO  = r"E:\wjzos\build-test\wjzos-initrd.iso"
LOG  = r"E:\wjzos\build-test\y6-serial.log"
PORT = 5633
OUT  = r"E:\wjzos\build-test"

try: os.remove(LOG)
except OSError: pass

p = subprocess.Popen([QEMU, "-M", "q35,usb=on", "-m", "512",
                      "-cdrom", ISO, "-device", "usb-kbd", "-device", "usb-tablet",
                      "-display", "none", "-vga", "std",
                      "-serial", "file:" + LOG,
                      "-qmp", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT,
                      "-no-reboot"],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(32)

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
    time.sleep(1.0)

absmove(16384, 3000)
time.sleep(1.2)
grab("y6-top.ppm")
absmove(16384, 29000)
time.sleep(1.2)
grab("y6-bottom.ppm")
p.kill()

for line in open(LOG, "r", errors="replace").read().splitlines():
    if "绝对指针报告" in line:
        print(line)
