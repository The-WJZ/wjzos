import socket, subprocess, time, os
QEMU=r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
LOG=r"E:\wjzos\build-test\digit.log"
try: os.remove(LOG)
except OSError: pass
p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m","512","-cdrom",r"E:\wjzos\build-test\wjzos-initrd.iso",
 "-device","usb-kbd","-device","usb-tablet","-display","none","-vga","std",
 "-serial","file:"+LOG,"-monitor","tcp:127.0.0.1:5697,server=on,wait=off","-no-reboot"],
 stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
t0=time.time()
while time.time()-t0<120:
    try:
        if "wjz@os:" in open(LOG,errors="replace").read(): break
    except OSError: pass
    time.sleep(1)
s=socket.create_connection(("127.0.0.1",5697),timeout=5); s.settimeout(0.5)
def key(k,pause=0.2):
    s.sendall(("sendkey %s\n"%k).encode()); time.sleep(pause)
time.sleep(2)
for ch in "echo 0123456789":
    key("spc" if ch==" " else ch)
key("ret",0.6); time.sleep(1.5)
s.close(); p.kill()
tail=open(LOG,errors="replace").read().splitlines()[-6:]
print("\n".join(tail))
