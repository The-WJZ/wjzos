import socket, subprocess, time, os

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
PORT = 5660

p = subprocess.Popen([QEMU, "-M", "q35,usb=on", "-m", "512",
                      "-cdrom", r"E:\wjzos\build-test\wjzos-initrd.iso",
                      "-device", "ahci,id=ahci",
                      "-drive", r"file=E:\wjzos\build-test\disk64.img,format=raw,if=none,id=d0",
                      "-device", "ide-hd,drive=d0,bus=ahci.0",
                      "-display", "none", "-vga", "std",
                      "-serial", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT,
                      "-no-reboot"],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(8)

s = socket.create_connection(("127.0.0.1", PORT), timeout=10)
s.settimeout(2)

def drain(t=1.0):
    end = time.time() + t
    out = b""
    while time.time() < end:
        try:
            d = s.recv(65536)
            if not d:
                break
            out += d
        except socket.timeout:
            pass
    return out.decode(errors="replace")

def send(txt):
    s.sendall(txt.encode())

print("=== boot screen ===")
print(drain(2)[-800:])

send("c")          # 进命令行
time.sleep(1.5)
print("=== cmdline ===")
print(drain(1.5)[-600:])

for cmd in ["ls", "ls (hd0)/", "cat (hd0)64+1", "multiboot2 (hd0)64+8588"]:
    send(cmd + "\n")
    time.sleep(2.5)
    print("=== %s ===" % cmd)
    print(drain(2)[-900:])

p.kill()
