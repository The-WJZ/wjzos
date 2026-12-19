import subprocess, time, os, socket, json, struct, zlib, sys
QEMU=r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
mb=sys.argv[1] if len(sys.argv)>1 else "16"
tag="tab"+mb
log=tag+".log"
try: os.remove(log)
except OSError: pass
p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m",mb,"-cdrom",r"E:\wjzos\build-test\wjzos-initrd.iso",
 "-device","usb-kbd","-device","usb-tablet","-vga","std","-serial","file:"+log,"-no-reboot","-display","none",
 "-qmp","tcp:127.0.0.1:4603,server,nowait"],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
t0=time.time()
while time.time()-t0<60:
    try: s=open(log,errors="replace").read()
    except OSError: s=""
    if "wjz@os:" in s: break
    time.sleep(1)
s=socket.create_connection(("127.0.0.1",4603),5); f=s.makefile("rw"); f.readline()
f.write(json.dumps({"execute":"qmp_capabilities"})+"\n"); f.flush(); f.readline()
def q(o):
    f.write(json.dumps(o)+"\n"); f.flush(); return f.readline()
def key(k,pause=0.12):
    q({"execute":"send-key","arguments":{"keys":[{"type":"qcode","data":k}]}}); time.sleep(pause)
def typ(t):
    for c in t:
        if c==" ": key("spc")
        elif c=="\n": key("ret")
        else: key(c)
W,H=1024,768
def move(x,y):
    q({"execute":"input-send-event","arguments":{"events":[
        {"type":"abs","data":{"axis":"x","value":int(x*32767/W)}},
        {"type":"abs","data":{"axis":"y","value":int(y*32767/H)}}]}}); time.sleep(0.3)
def click(x,y):
    move(x,y)
    q({"execute":"input-send-event","arguments":{"events":[{"type":"btn","data":{"down":True,"button":"left"}}]}}); time.sleep(0.15)
    q({"execute":"input-send-event","arguments":{"events":[{"type":"btn","data":{"down":False,"button":"left"}}]}}); time.sleep(0.6)
def cap(name):
    q({"execute":"screendump","arguments":{"filename":name+".ppm"}}); time.sleep(0.6)
    d=open(name+".ppm","rb").read()
    i=0; toks=[]
    while len(toks)<4:
        while d[i:i+1].isspace(): i+=1
        j=i
        while not d[j:j+1].isspace(): j+=1
        toks.append(d[i:j]); i=j
    i+=1; w,h=int(toks[1]),int(toks[2]); px=d[i:]
    rows=b''.join(b'\x00'+px[y*w*3:(y+1)*w*3] for y in range(h))
    ch2=lambda t,dat: struct.pack('>I',len(dat))+t+dat+struct.pack('>I',zlib.crc32(t+dat)&0xffffffff)
    open(name+".png","wb").write(b'\x89PNG\r\n\x1a\n'+ch2(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+ch2(b'IDAT',zlib.compress(rows,6))+ch2(b'IEND',b''))
    os.remove(name+".ppm"); print("saved",name+".png",flush=True)
typ("echo first-tab\n"); time.sleep(0.8)
click(188,18)          # "+"
time.sleep(1.0); typ("echo second-tab\n"); time.sleep(0.8)
cap(tag+"-a")          # 当前应为 终端 2
click(92,18)           # 切回 终端 1
time.sleep(1.2); cap(tag+"-b")
click(232,18)          # 切回 终端 2
time.sleep(1.2); cap(tag+"-c")
print(open(log,errors="replace").read()[-200:])
p.kill()
