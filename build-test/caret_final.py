import os, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU=T.QEMU; ISO=os.path.join(BASE,"wjzos-hybrid.iso")
PORT=4671; serial=os.path.join(BASE,"caret-final.log")
KEYS={" ":"spc","-":"minus","/":"slash",".":"dot",":":"shift-semicolon","\n":"ret"}
def typ(m,s):
    for c in s: m.key(KEYS.get(c,c),0.12)
if os.path.exists(serial): os.remove(serial)
p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m","512","-display","none","-serial","file:"+serial,"-net","none","-no-shutdown","-drive","file=%s,format=raw,if=virtio"%ISO,"-monitor","tcp:127.0.0.1:%d,server,nowait"%PORT],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
try:
    assert T.wait_prompt(serial,timeout=300)
    time.sleep(1.0)
    m=T.Mon(PORT); time.sleep(0.5)
    m.shot("caret-final-prompt")
    typ(m,"help\n"); time.sleep(6)
    m.shot("caret-final-help")
    typ(m,"settings\n"); time.sleep(8)
    m.shot("caret-final-settings")
    m.cmd("quit",0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
t=open(serial,errors="replace").read()
print(t[-700:])
