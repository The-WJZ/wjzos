import os, subprocess, time
BASE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
evs = ["usb_uhci_mmio_writew","usb_uhci_mmio_readw","usb_uhci_reset","usb_uhci_schedule_start",
       "usb_uhci_td_load","usb_uhci_td_complete","usb_uhci_packet_add","usb_uhci_queue_add"]
args = [QEMU, "-cdrom", os.path.join(BASE,"wjzos-initrd.iso"), "-m", "1G", "-display", "none", "-vga", "std",
        "-usb", "-device", "usb-kbd"]
for e in evs: args += ["-trace", "enable=" + e]
args += ["-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
        "-drive", "id=disk0,file=E:/wjzos/build-test/testdisk.ext2,format=raw,if=virtio",
        "-serial", "file:E:/wjzos/build-test/trace2-serial.log", "-no-reboot"]
with open(os.path.join(BASE,"uhci-trace2.log"), "wb") as f:
    p = subprocess.Popen(args, cwd=BASE, stdout=f, stderr=subprocess.STDOUT)
    time.sleep(300)
    p.kill(); p.wait()
print("done")
