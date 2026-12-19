import socket, subprocess, time, os, json

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO  = r"E:\wjzos\build-test\wjzos-initrd.iso"
LOG  = r"E:\wjzos\build-test\y4-serial.log"
PORT = 5631

try: os.remove(LOG)
except OSError: pass

p = subprocess.Popen([QEMU, "-M", "q35,usb=on", "-m", "512",
                      "-cdrom", ISO, "-device", "usb-kbd", "-device", "usb-tablet",
                      "-display", "none", "-vga", "std",
                      "-serial", "file:" + LOG,
                      "-qmp", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT,
                      "-no-reboot"],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(14)

s = socket.create_connection(("127.0.0.1", PORT), timeout=10)
s.settimeout(10)
f = s.makefile("rwb")

def rd():
    line = f.readline()
    print("<<", line.decode(errors="replace").strip()[:200])
    return line

def send(o):
    print(">>", json.dumps(o)[:160])
    f.write((json.dumps(o) + "\n").encode()); f.flush()

try:
    rd()
except Exception as e:
    print("greeting failed:", e)

send({"execute": "qmp_capabilities"})
try: rd()
except Exception as e: print("cap failed:", e)

def absmove(x, y):
    send({"execute": "input-send-event", "arguments": {"events": [
        {"type": "abs", "data": {"axis": "x", "value": x}},
        {"type": "abs", "data": {"axis": "y", "value": y}}]}})
    try: rd()
    except Exception as e: print("ev failed:", e)

absmove(16384, 4000)
time.sleep(1.5)
absmove(16384, 28000)
time.sleep(2)
p.kill()

print("--- serial ---")
for line in open(LOG, "r", errors="replace").read().splitlines():
    if "触控" in line or "绝对指针报告" in line:
        print(line)
