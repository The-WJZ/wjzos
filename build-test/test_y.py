import subprocess, time, socket, os, sys

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
ISO  = r"E:\wjzos\build-test\wjzos-initrd.iso"
LOG  = r"E:\wjzos\build-test\y-serial.log"
PORT = 5620

if os.path.exists(LOG):
    os.remove(LOG)

args = [QEMU, "-M", "q35,usb=on", "-device", "usb-kbd", "-device", "usb-tablet",
        "-cdrom", ISO, "-m", "512", "-display", "none", "-vga", "std",
        "-serial", "file:" + LOG,
        "-monitor", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT]
p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
time.sleep(15)
if p.poll() is not None:
    print("qemu exited:", p.returncode)
    print(p.stderr.read().decode(errors="replace")[:500])
    sys.exit(1)

def mon(cmds):
    s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
    s.recv(8192)
    for c in cmds:
        s.sendall((c + "\n").encode())
        time.sleep(0.4)
        try:
            s.recv(8192)
        except Exception:
            pass
    s.close()

# 1) 往上走(主机坐标 y 减小)
mon(["mouse_move 0 -300", "mouse_move 0 -300", "mouse_move 0 -300"])
time.sleep(1)
# 2) 往下走
mon(["mouse_move 0 200", "mouse_move 0 200", "mouse_move 0 200"])
time.sleep(1)
# 3) 往右走
mon(["mouse_move 300 0", "mouse_move 300 0"])
time.sleep(1)
p.terminate()
time.sleep(1)

print("--- 绝对指针报告 ---")
for line in open(LOG, encoding="utf-8", errors="replace"):
    if "绝对指针报告" in line or "W J Z" in line or "0.1." in line:
        print(line.rstrip())
