import subprocess, time, socket, os, sys

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO  = r"E:\wjzos\build-test\wjzos-initrd.iso"
LOG  = r"E:\wjzos\build-test\ehci-serial.log"
PORT = 5612

for f in (LOG,):
    if os.path.exists(f):
        os.remove(f)

args = [QEMU, "-M", "q35,usb=on", "-device", "usb-kbd", "-device", "usb-tablet",
        "-cdrom", ISO, "-m", "512", "-display", "none", "-vga", "std",
        "-serial", "file:" + LOG, "-monitor", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT]
p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
time.sleep(14)
if p.poll() is not None:
    print("qemu exited:", p.returncode, p.stderr.read().decode(errors="replace")[:400])
    sys.exit(1)

def mon(cmd):
    s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
    s.recv(4096)
    s.sendall((cmd + "\n").encode())
    time.sleep(0.3)
    s.recv(4096)
    s.close()

# 先在中间, 再往"上/左"和"下/右"各走一大步
mon("mouse_move 0 0")
time.sleep(0.5)
mon("mouse_move -300 -300")   # 主机指针往左上
time.sleep(0.5)
mon("mouse_move 600 600")     # 再往右下
time.sleep(1)
p.terminate()
time.sleep(1)
print("--- serial ---")
for line in open(LOG, encoding="utf-8", errors="replace"):
    if "绝对指针报告" in line or "WJZOS 0.1.5" in line or "HID" in line:
        print(line.rstrip())
