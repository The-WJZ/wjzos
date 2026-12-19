import os, shutil, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU = T.QEMU
IMG = os.path.join(BASE, "u89.img")
shutil.copyfile(os.path.join(BASE, "wjzos-0.1.8.iso"), IMG)
serial = os.path.join(BASE, "u89.log"); PORT = 4751
KEYS = {" ":"spc","-":"minus","/":"slash",".":"dot",":":"shift-semicolon","\n":"ret"}
def typ(m, s):
    for c in s: m.key(KEYS.get(c, c), 0.12)

def boot(net):
    args = [QEMU,"-M","q35,usb=on","-m","512","-display","none","-serial","file:"+serial,
            "-no-shutdown","-drive","file=%s,format=raw,if=virtio"%IMG]
    if net: args += ["-netdev","user,id=n0","-device","e1000,netdev=n0"]
    args += ["-monitor","tcp:127.0.0.1:%d,server,nowait"%PORT]
    return subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

if os.path.exists(serial): os.remove(serial)

p = boot(True)
try:
    assert T.wait_prompt(serial, timeout=300)
    time.sleep(1); m = T.Mon(PORT); time.sleep(0.4)
    typ(m, "net dhcp\n"); time.sleep(6)
    typ(m, "account server 10.0.2.2\n"); time.sleep(2)
    typ(m, "settings\n"); time.sleep(5)
    for i in range(5): m.key("tab", 0.35)
    time.sleep(1.2)
    for i in range(3): m.key("down", 0.35)
    time.sleep(0.8)
    m.key("ret", 0.3); time.sleep(8)
    m.shot("u89-01-offer")
    m.key("ret", 0.3); time.sleep(55)
    m.shot("u89-02-done")
    m.cmd("quit", 0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
    time.sleep(1)

# 同一块盘再启动一次: 应看到 0.1.9 且当前槽 b
p = boot(False)
try:
    assert T.wait_prompt(serial, timeout=300)
    time.sleep(2); m = T.Mon(PORT); time.sleep(0.6)
    m.shot("u89-03-afterboot")
    m.cmd("quit", 0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
    log = open(serial, "rb").read().decode("utf-8", "ignore")
    i = log.rfind("当前")
    print(log[max(0,i-80):i+40])
