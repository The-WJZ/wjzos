import subprocess, time, os, sys
QEMU=r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
def try_mem(mb):
    log=r"E:\wjzos\build-test\mem%d.log"%mb
    try: os.remove(log)
    except OSError: pass
    p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m",str(mb),"-cdrom",r"E:\wjzos\build-test\wjzos-initrd.iso",
        "-device","usb-kbd","-device","usb-tablet","-display","none","-vga","std",
        "-serial","file:"+log,"-no-reboot"],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    ok=False
    t0=time.time()
    while time.time()-t0<70:
        try:
            t=open(log,errors="replace").read()
        except OSError:
            t=""
        if "wjz@os:" in t: ok=True; break
        if "PANIC" in t or "panic" in t: break
        time.sleep(1)
    el=time.time()-t0
    p.kill()
    try: t=open(log,errors="replace").read()
    except OSError: t=""
    tail=[l for l in t.splitlines() if l.strip()][-3:]
    print("%3d MB -> %s  %.1fs  %s" % (mb, "OK" if ok else "FAIL", el, " | ".join(tail)))
for mb in (64,32,24,16,12,8):
    try_mem(mb)
