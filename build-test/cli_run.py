"""cli_run.py — 命令行 install/run 是否也崩"""
import os, shutil, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU = T.QEMU
IMG = os.path.join(BASE, "cli-disk.img"); DATA = os.path.join(BASE, "cli-data.img")
shutil.copyfile(os.path.join(BASE, "wjzos-0.1.9.iso"), IMG)
shutil.copyfile(os.path.join(BASE, "wjzos-data.ext2"), DATA)
serial = os.path.join(BASE, "cli.log"); PORT = 4774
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
    typ(m, "pkg install sysinfo\n"); time.sleep(8)
    m.shot("cli-01-installed")
    typ(m, "pkg run sysinfo\n"); time.sleep(4)
    m.shot("cli-02-ran")
    m.cmd("quit", 0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()
    log = open(serial, "rb").read().decode("utf-8", "ignore")
    i = log.find("pkg install")
    print(log[i-30:] if i > 0 else log[-800:])
