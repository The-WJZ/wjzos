import socket, subprocess, time, os

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
PORT = 5670
LOG = r"E:\wjzos\build-test\g5.log"
for f in (LOG,):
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
time.sleep(9)

s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
s.settimeout(1.0)
time.sleep(0.3)

def key(k, pause=0.08):
    s.sendall(("sendkey %s\n" % k).encode())
    time.sleep(pause)

def typ(text):
    for ch in text:
        if ch == " ":
            key("spc")
        elif ch == "(":
            key("shift-9")
        elif ch == ")":
            key("shift-0")
        elif ch == "+":
            key("shift-equal")
        elif ch == "/":
            key("slash")
        elif ch == ".":
            key("dot")
        elif ch.isdigit():
            key(ch)
        else:
            key(ch)

def enter():
    key("ret", 0.4)

key("c", 1.2)     # 进命令行
for cmd in ["ls", "ls (hd0)", "cat (hd0)64+1"]:
    typ(cmd); enter(); time.sleep(1.5)

s.close()
p.kill()

txt = open(LOG, "r", errors="replace").read()
print("=== serial tail ===")
print(txt[-2500:])
