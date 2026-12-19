import os, subprocess, sys, time
BASE = r"E:\wjzos\build-test"; sys.path.insert(0, BASE)
import test_settings as T
QEMU=T.QEMU; ISO=os.path.join(BASE,"wjzos-hybrid.iso")
PORT=4661; serial=os.path.join(BASE,"caret.log")
for i in range(16):
    p=os.path.join(BASE,"caret-%02d.ppm"%i)
    if os.path.exists(p): os.remove(p)
if os.path.exists(serial): os.remove(serial)
p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m","512","-display","none","-serial","file:"+serial,"-net","none","-no-shutdown","-drive","file=%s,format=raw,if=virtio"%ISO,"-monitor","tcp:127.0.0.1:%d,server,nowait"%PORT],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
try:
    assert T.wait_prompt(serial,timeout=240)
    time.sleep(1.0)
    m=T.Mon(PORT); time.sleep(0.3)
    for i in range(14):
        m.cmd("screendump %s" % os.path.join(BASE,"caret-%02d.ppm"%i))
        time.sleep(0.13)
    m.cmd("quit",0.2)
finally:
    try: p.wait(timeout=10)
    except subprocess.TimeoutExpired: p.kill()

def load(path):
    d=open(path,"rb").read()
    # P6 header: magic, w, h, maxval
    parts=d.split(b"\n",3)
    assert parts[0]==b"P6", parts[0]
    w,h=map(int,parts[1].split()); 
    return w,h,parts[3]

imgs=[]
for i in range(14):
    w,h,px=load(os.path.join(BASE,"caret-%02d.ppm"%i)); imgs.append((w,h,px))
w,h,_=imgs[0]; print("size",w,h,"bytes",len(imgs[0][2]))
# 只看底部 3 行文字区域 (prompt 所在行)
def row_diff(a,b,y0,y1):
    n=0
    for y in range(y0,y1):
        o=(y*w)*3
        n+=sum(1 for i in range(w*3) if a[o+i]!=b[o+i])
    return n
base=imgs[0][2]
for i,(_,_,px) in enumerate(imgs):
    print(i, "diff rows 140..170:", row_diff(base,px,140,170))
