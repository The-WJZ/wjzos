import os, shutil, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU = T.QEMU
OLD = os.path.join(BASE, "ab-old.img")
shutil.copyfile(os.path.join(BASE, "old-0.1.7.iso"), OLD)
serial = os.path.join(BASE, "upd-018.log")
PORT = 4691
KEYS = {" ":"spc","-":"minus","/":"slash",".":"dot",":":"shift-semicolon","\n":"ret"}
def typ(m, s):
    for c in s: m.key(KEYS.get(c, c), 0.12)
if os.path.exists(serial): os.remove(serial)
p = subprocess.Popen([QEMU,"-M","q35,usb=on","-m","512","-display","none","-serial","file:"+serial,
    "-no-shutdown","-drive","file=%s,format=raw,if=virtio"%OLD,
    "-netdev","user,id=n0","-device","e1000,netdev=n0",
    "-monitor","tcp:127.0.0.1:%d,server,nowait"%PORT],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
try:
    assert T.wait_prompt(serial, timeout=300)
    time.sleep(1); m = T.Mon(PORT); time.sleep(0.4)
    typ(m, "net dhcp\n"); time.sleep(6)
    typ(m, "account server 10.0.2.2\n"); time.sleep(2)
    typ(m, "update\n"); time.sleep(8)
    m.shot("upd-01-check")
    typ(m, "update -i\n")
    t0 = time.time()
    while time.time() - t0 < 150:
        if "已切到槽" in open(serial, errors="replace").read(): break
        time.sleep(2)
    time.sleep(1)
    m.shot("upd-02-install")
    typ(m, "reboot\n"); time.sleep(4)
    mark = len(open(serial, errors="replace").read())
    t0 = time.time()
    while time.time() - t0 < 240:
        if "wjz@os" in open(serial, errors="replace").read()[mark:]: break
        time.sleep(2)
    time.sleep(2)
    m.shot("upd-03-after-reboot")
    m.cmd("quit", 0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
t = open(serial, errors="replace").read()
print("=== tail ===")
print(t[-1400:])
