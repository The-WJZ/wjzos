import os, subprocess, time
BASE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
args = [QEMU, "-cdrom", os.path.join(BASE,"wjzos-initrd.iso"), "-m", "1G", "-display", "none", "-vga", "std",
        "-usb", "-device", "usb-kbd", "-trace", "enable=usb_uhci*",
        "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
        "-drive", "id=disk0,file=E:/wjzos/build-test/testdisk.ext2,format=raw,if=virtio",
        "-serial", "file:E:/wjzos/build-test/trace-serial.log", "-no-reboot"]
with open(os.path.join(BASE,"uhci-trace.log"), "wb") as f:
    p = subprocess.Popen(args, cwd=BASE, stdout=f, stderr=subprocess.STDOUT)
    time.sleep(260)
    p.kill(); p.wait()
print("done")
