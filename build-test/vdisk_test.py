"""vdisk_test.py — 把 ISO 当可写 virtio 磁盘挂上去, 看 BIOS / UEFI 能不能起来
用法: python vdisk_test.py <bios|uefi> <tag>
"""
import subprocess, sys, time, os, shutil

HERE = r"E:\wjzos\build-test"
QEMU = r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
CODE = r"E:\toolchain\msys64\clang64\share\qemu\edk2-x86_64-code.fd"
VARS_T = r"E:\toolchain\msys64\clang64\share\qemu\edk2-i386-vars.fd"
ISO = os.path.join(HERE, "wjzos-hybrid.iso")

mode, tag = sys.argv[1], sys.argv[2]
serial = os.path.join(HERE, tag + "-vdisk-serial.log")
if os.path.exists(serial): os.remove(serial)

args = [QEMU, "-M", "q35,usb=on", "-m", "256", "-display", "none",
        "-serial", "file:" + serial, "-no-reboot",
        "-drive", "id=hd0,file=%s,format=raw,if=none" % ISO,
        "-device", "virtio-blk-pci,drive=hd0"]
if mode == "uefi":
    vf = os.path.join(HERE, tag + "-VARS.fd")
    shutil.copyfile(VARS_T, vf)
    args += ["-drive", "if=pflash,format=raw,readonly=on,file=" + CODE,
             "-drive", "if=pflash,format=raw,file=" + vf,
             "-debugcon", "file:" + os.path.join(HERE, tag + "-ovmf.log"),
             "-global", "isa-debugcon.iobase=0x402"]

p = subprocess.Popen(args, stdout=subprocess.DEVNULL,
                     stderr=open(os.path.join(HERE, tag + "-vdisk-err.log"), "w"))
t0 = time.time(); ok = False
while time.time() - t0 < 100:
    time.sleep(2)
    if p.poll() is not None: break
    try: txt = open(serial, errors="replace").read()
    except OSError: continue
    if "wjz@os" in txt: ok = True; break
el = time.time() - t0
p.kill()
try: p.wait(5)
except Exception: pass
print("%-6s %-6s %5.1fs" % (tag, "PASS" if ok else "FAIL", el))
print("  串口尾巴: " + " | ".join(open(serial, errors="replace").read().splitlines()[-6:]))
sys.exit(0 if ok else 1)
