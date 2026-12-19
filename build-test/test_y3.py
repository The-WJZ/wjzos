import socket, subprocess, time, os, sys

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO  = r"E:\wjzos\build-test\wjzos-initrd.iso"
LOG  = r"E:\wjzos\build-test\y3-serial.log"
PORT = 5630

try: os.remove(LOG)
except OSError: pass

p = subprocess.Popen([QEMU, "-M", "q35,usb=on", "-m", "512",
                      "-cdrom", ISO, "-device", "usb-kbd", "-device", "usb-tablet",
                      "-display", "sdl", "-vga", "std",
                      "-serial", "file:" + LOG,
                      "-monitor", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT,
                      "-no-reboot"],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(14)

def hmp(cmd):
    s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
    s.settimeout(1.0)
    time.sleep(0.3)
    s.sendall((cmd + "\n").encode())
    time.sleep(1.0)
    try:
        print(s.recv(65536).decode(errors="replace")[-400:])
    except Exception:
        pass
    s.close()

hmp("mouse_move 512 200")
time.sleep(1)
hmp("mouse_move 512 600")
time.sleep(2)
p.kill()

txt = open(LOG, "r", errors="replace").read()
for line in txt.splitlines():
    if "触控" in line or "绝对指针" in line or "鼠标报告" in line:
        print(line)
