"""store_off.py — 冷启动直接离线进商店"""
import os, shutil, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU = T.QEMU
VER = open(os.path.join(BASE, "version.txt"), encoding="utf-8-sig").read().strip()
IMG = os.path.join(BASE, "st-disk.img"); DATA = os.path.join(BASE, "st-data.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
shutil.copyfile(os.path.join(BASE, "wjzos-data.ext2"), DATA)
serial = os.path.join(BASE, "store.log"); PORT = 4776
KEYS = {" ":"spc","-":"minus","/":"slash",".":"dot",":":"shift-semicolon","\n":"ret"}
def typ(m, s):
    for c in s: m.key(KEYS.get(c, c), 0.12)
if os.path.exists(serial): os.remove(serial)
p = subprocess.Popen([QEMU,"-M","q35,usb=on","-m","512","-display","none","-serial","file:"+serial,
    "-no-shutdown","-drive","file=%s,format=raw,if=virtio"%IMG,
    "-drive","file=%s,format=raw,if=virtio"%DATA,
    "-netdev","user,id=n0","-device","e1000,netdev=n0",
    "-monitor","tcp:127.0.0.1:%d,server,nowait"%PORT],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
try:
    assert T.wait_prompt(serial, timeout=300)
    time.sleep(1); m = T.Mon(PORT); time.sleep(0.4)
    typ(m, "net dhcp\n"); time.sleep(6)
    typ(m, "account server 10.9.9.9\n"); time.sleep(2)
    typ(m, "store\n"); time.sleep(1.2); m.shot("off-01-early"); time.sleep(4); m.shot("off-02-late")
    m.key("esc", 0.4); time.sleep(1.5); m.shot("off-03-exit")
    m.cmd("quit", 0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
    log = open(serial, "rb").read().decode("utf-8", "ignore")
    i = log.find("store")
    print(log[i:] if i >= 0 else log[-500:])
