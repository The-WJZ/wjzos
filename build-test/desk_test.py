"""desk_test.py — 桌面启动、进商店、回桌面、回终端"""
import os, shutil, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU = T.QEMU
VER = open(os.path.join(BASE, "version.txt"), encoding="utf-8-sig").read().strip()
IMG = os.path.join(BASE, "dk-disk.img")
shutil.copyfile(os.path.join(BASE, "wjzos-%s.iso" % VER), IMG)
serial = os.path.join(BASE, "desk.log"); PORT = 4781
if os.path.exists(serial): os.remove(serial)
p = subprocess.Popen([QEMU,"-M","q35,usb=on","-m","512","-display","none","-serial","file:"+serial,
    "-no-shutdown","-drive","file=%s,format=raw,if=virtio"%IMG,
    "-netdev","user,id=n0","-device","e1000,netdev=n0",
    "-monitor","tcp:127.0.0.1:%d,server,nowait"%PORT],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
try:
    t0 = time.time()
    while time.time() - t0 < 120:
        if os.path.exists(serial) and b"start_mode" in open(serial, "rb").read():
            break
        time.sleep(0.3)
    time.sleep(4)
    m = T.Mon(PORT); time.sleep(0.4)
    m.shot("desk-01-home")
    m.key("ret", 0.4); time.sleep(5)          # 默认选中「应用商店」→ 进商店
    m.shot("desk-02-store")
    m.key("esc", 0.4); time.sleep(2)          # 退商店 → 回桌面
    m.shot("desk-03-back")
    m.key("right", 0.3); time.sleep(0.4)
    m.key("right", 0.3); time.sleep(0.4)      # 选到「终端」
    m.key("ret", 0.4); time.sleep(2)
    m.shot("desk-04-shell")
    m.cmd("quit", 0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
    log = open(serial, "rb").read().decode("utf-8", "ignore")
    tail = log[log.rfind("start_mode"):]
    print(tail[-600:])
