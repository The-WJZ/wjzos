"""store_test.py — 图形商店回归: 打开 UI / 装一个包 / 退出
数据盘用一次性副本, 免得污染 wjzos-data.ext2
"""
import os, shutil, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU = T.QEMU
IMG = os.path.join(BASE, "st-disk.img")
DATA = os.path.join(BASE, "st-data.img")
shutil.copyfile(os.path.join(BASE, "wjzos-0.1.9.iso"), IMG)
shutil.copyfile(os.path.join(BASE, "wjzos-data.ext2"), DATA)
serial = os.path.join(BASE, "store.log"); PORT = 4771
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
    typ(m, "account server 10.0.2.2\n"); time.sleep(2)
    typ(m, "store\n"); time.sleep(6)
    m.shot("store-01-list")
    m.key("down", 0.4); time.sleep(0.6)
    m.key("down", 0.4); time.sleep(0.6)
    m.shot("store-02-sel")
    m.key("ret", 0.3); time.sleep(8)          # 装第三个 (vm)
    m.shot("store-03-done")
    m.key("ret", 0.3); time.sleep(2)          # 关弹窗
    m.key("tab", 0.4); time.sleep(1.5)        # 切到「已安装」
    m.shot("store-04-installed")
    m.key("esc", 0.4); time.sleep(2)
    m.shot("store-05-exit")
    m.cmd("quit", 0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
    log = open(serial, "rb").read().decode("utf-8", "ignore")
    print(log[-1200:])
