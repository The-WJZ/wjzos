import subprocess, time, os
QEMU=r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
def t(mb,secs=45):
    log="m%d.log"%mb
    try: os.remove(log)
    except OSError: pass
    p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m",str(mb),"-cdrom",r"E:\wjzos\build-test\wjzos-initrd.iso",
        "-display","none","-serial","file:"+log,"-no-reboot"],
        stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    ok=False; t0=time.time()
    while time.time()-t0<secs:
        try: s=open(log,errors="replace").read()
        except OSError: s=""
        if "wjz@os:" in s: ok=True; break
        time.sleep(1)
    p.kill()
    print(mb,"OK" if ok else "FAIL","%.0fs"%(time.time()-t0),flush=True)
for mb in (56,48,40,36): t(mb)
