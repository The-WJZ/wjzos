import os, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU=T.QEMU; ISO=os.path.join(BASE,"wjzos-hybrid.iso"); DISK=os.path.join(BASE,"wjzos-data.ext2")
PORT=4651; serial=os.path.join(BASE,"data-persist.log")
KEYS={" ": "spc","-":"minus","/":"slash",".":"dot",":":"shift-semicolon","\n":"ret"}
def typ(m,s):
    for c in s: m.key(KEYS.get(c,c),0.12)
if os.path.exists(serial): os.remove(serial)
p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m","512","-display","none","-serial","file:"+serial,"-net","none","-no-shutdown","-drive","file=%s,format=raw,if=virtio"%ISO,"-drive","file=%s,format=raw,if=virtio"%DISK,"-monitor","tcp:127.0.0.1:%d,server,nowait"%PORT],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
try:
    assert T.wait_prompt(serial,timeout=240)
    m=T.Mon(PORT); time.sleep(1)
    typ(m,"account server 10.9.8.7\n"); time.sleep(4)
    m.shot("data-write")
    mark=len(open(serial,errors="replace").read())
    typ(m,"reboot\n"); time.sleep(3)
    t0=time.time()
    while time.time()-t0<240:
        if "wjz@os" in open(serial,errors="replace").read()[mark:]: break
        time.sleep(2)
    time.sleep(2)
    typ(m,"account\n"); time.sleep(4)
    m.shot("data-persist")
    m.cmd("quit",0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
t=open(serial,errors="replace").read(); print(t[-1800:])
