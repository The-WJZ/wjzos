"""store_final.py — 0.1.10 图形商店验收: 列表/安装/运行/已装/退出 + 离线兜底"""
import os, shutil, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU = T.QEMU
VER = open(os.path.join(BASE, "version.txt"), encoding="utf-8-sig").read().strip()
ISO = os.path.join(BASE, "wjzos-%s.iso" % VER)
IMG = os.path.join(BASE, "st-disk.img"); DATA = os.path.join(BASE, "st-data.img")
shutil.copyfile(ISO, IMG); shutil.copyfile(os.path.join(BASE, "wjzos-data.ext2"), DATA)
serial = os.path.join(BASE, "store.log"); PORT = 4775
KEYS = {" ":"spc","-":"minus","/":"slash",".":"dot",":":"shift-semicolon","\n":"ret"}
def typ(m, s):
    for c in s: m.key(KEYS.get(c, c), 0.12)
if os.path.exists(serial): os.remove(serial)
args = [QEMU,"-M","q35,usb=on","-m","512","-display","none","-serial","file:"+serial,
    "-no-shutdown","-drive","file=%s,format=raw,if=virtio"%IMG,
    "-drive","file=%s,format=raw,if=virtio"%DATA,
    "-netdev","user,id=n0","-device","e1000,netdev=n0",
    "-monitor","tcp:127.0.0.1:%d,server,nowait"%PORT]
img_extra = []
p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
try:
    assert T.wait_prompt(serial, timeout=300)
    time.sleep(1); m = T.Mon(PORT); time.sleep(0.4)
    typ(m, "net dhcp\n"); time.sleep(6)
    typ(m, "account server 10.0.2.2\n"); time.sleep(2)
    typ(m, "store\n"); time.sleep(5)
    m.shot("fin-01-list")
    m.key("down", 0.4); time.sleep(0.6)
    m.key("down", 0.4); time.sleep(0.6)
    m.key("ret", 0.4); time.sleep(9)      # 装 虚拟机面板
    m.shot("fin-02-done")
    m.key("ret", 0.4); time.sleep(1.5)
    m.key("ret", 0.4); time.sleep(4)      # 运行它
    m.shot("fin-03-run")
    m.key("ret", 0.4); time.sleep(1.5)
    m.key("tab", 0.4); time.sleep(1.3)
    m.shot("fin-04-installed")
    m.key("esc", 0.4); time.sleep(2)
    m.shot("fin-05-exit")
    # 离线兜底: 指向不存在的服务器再进商店, 清单应退回内置
    typ(m, "account server 10.9.9.9\n"); time.sleep(1.5)
    typ(m, "store\n"); time.sleep(6)
    m.shot("fin-06-offline")
    m.key("esc", 0.4); time.sleep(1.5)
    typ(m, "account server 10.0.2.2\n"); time.sleep(1)
    m.cmd("quit", 0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
    log = open(serial, "rb").read().decode("utf-8", "ignore")
    i = log.find("WJZOS 0.1.10")
    print(log[i:i+120] if i >= 0 else log[:200])
    tail = log[log.rfind("account server 10.9.9.9"):]
    print(tail[-400:])
