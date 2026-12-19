import os, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU=T.QEMU; ISO=os.path.join(BASE,"wjzos-hybrid.iso")
PORT=4661; serial=os.path.join(BASE,"caret.log")
if os.path.exists(serial): os.remove(serial)
p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m","512","-display","none","-serial","file:"+serial,"-net","none","-no-shutdown","-drive","file=%s,format=raw,if=virtio"%ISO,"-monitor","tcp:127.0.0.1:%d,server,nowait"%PORT],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
try:
    assert T.wait_prompt(serial,timeout=240)
    time.sleep(1.0)
    m=T.Mon(PORT); time.sleep(0.5)
    m.shot("caret-a"); time.sleep(0.26)
    m.shot("caret-b"); time.sleep(0.30)
    m.shot("caret-c")
    m.cmd("quit",0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()

from PIL import Image, ImageChops
ims=[Image.open(os.path.join(BASE,"caret-%s.png"%n)).convert("RGB") for n in ("a","b","c")]
for name,im in zip("abc",ims):
    print(name, im.size)
d1=ImageChops.difference(ims[0],ims[1]); d2=ImageChops.difference(ims[1],ims[2])
print("a-b bbox", d1.getbbox())
print("b-c bbox", d2.getbbox())
