import subprocess, time, os, sys

QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
LOG = r"E:\wjzos\build-test\g4.log"
for f in (LOG,):
    try: os.remove(f)
    except OSError: pass

args = [QEMU, "-M", "q35,usb=on", "-m", "512",
        "-cdrom", r"E:\wjzos\build-test\wjzos-initrd.iso",
        "-device", "ahci,id=ahci",
        "-drive", r"file=E:\wjzos\build-test\disk64.img,format=raw,if=none,id=d0",
        "-device", "ide-hd,drive=d0,bus=ahci.0",
        "-display", "none", "-vga", "std",
        "-serial", "file:" + LOG, "-no-reboot"]
if os.environ.get("NODISK"):
    i = args.index("-device")
    args = args[:i] + args[i+5:]

p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(int(os.environ.get("WAIT", "45")))
p.kill()
size = os.path.getsize(LOG) if os.path.exists(LOG) else 0
print("serial bytes:", size)
txt = open(LOG, "r", errors="replace").read()
lines = [l for l in txt.splitlines() if l.strip() and "|||" not in l]
print("\n".join(lines[:35]))
