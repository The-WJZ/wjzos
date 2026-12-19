import os, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU=T.QEMU; ISO=os.path.join(BASE,"wjzos-hybrid.iso")
PORT=4681; serial=os.path.join(BASE,"dialog.log")
KEYS={" ":"spc","-":"minus","/":"slash",".":"dot",":":"shift-semicolon","\n":"ret"}
def typ(m,s):
    for c in s: m.key(KEYS.get(c,c),0.12)
if os.path.exists(serial): os.remove(serial)
p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m","512","-display","none","-serial","file:"+serial,"-no-shutdown",
    "-drive","file=%s,format=raw,if=virtio"%ISO,
    "-netdev","user,id=n0","-device","e1000,netdev=n0",
    "-monitor","tcp:127.0.0.1:%d,server,nowait"%PORT],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
try:
    assert T.wait_prompt(serial,timeout=300)
    time.sleep(1.0)
    m=T.Mon(PORT); time.sleep(0.4)
    typ(m,"net dhcp\n"); time.sleep(6)
    typ(m,"account server 10.0.2.2\n"); time.sleep(2)
    typ(m,"settings\n"); time.sleep(5)
    m.shot("dlg-00-page")
    for i in range(5): m.key("tab",0.35)
    time.sleep(1.5); m.shot("dlg-01-acct")
    for i in range(3): m.key("down",0.35)
    time.sleep(1.0)
    m.key("ret",0.3)
    time.sleep(9)
    m.shot("dlg-02-dialog")
    m.key("ret",0.3)          # 点「好的」
    time.sleep(3)
    m.shot("dlg-03-after")
    m.cmd("quit",0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
print(open(serial,errors="replace").read()[-500:])
