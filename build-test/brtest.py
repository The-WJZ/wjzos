import subprocess, time, os, socket, json, struct, zlib, sys
QEMU=r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
mb=sys.argv[1] if len(sys.argv)>1 else "16"
tag="br"+mb
log=tag+".log"
try: os.remove(log)
except OSError: pass
p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m",mb,"-cdrom",r"E:\wjzos\build-test\wjzos-initrd.iso",
 "-device","usb-kbd","-device","usb-tablet","-device","e1000,netdev=n0","-netdev","user,id=n0",
 "-vga","std","-serial","file:"+log,"-no-reboot","-display","none",
 "-qmp","tcp:127.0.0.1:4604,server,nowait"],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
t0=time.time()
while time.time()-t0<60:
    try: s=open(log,errors="replace").read()
    except OSError: s=""
    if "wjz@os:" in s: break
    time.sleep(1)
s=socket.create_connection(("127.0.0.1",4604),5); f=s.makefile("rw"); f.readline()
f.write(json.dumps({"execute":"qmp_capabilities"})+"\n"); f.flush(); f.readline()
def q(o):
    f.write(json.dumps(o)+"\n"); f.flush(); return f.readline()
def key(k,pause=0.10):
    q({"execute":"send-key","arguments":{"keys":[{"type":"qcode","data":k}]}}); time.sleep(pause)
def combo(*ks):
    q({"execute":"send-key","arguments":{"keys":[{"type":"qcode","data":k} for k in ks]}}); time.sleep(0.12)
def typ(t):
    for c in t:
        if c==" ": key("spc")
        elif c=="\n": key("ret")
        elif c=="/": key("slash")
        elif c==":": combo("shift","semicolon")
        elif c==".": key("dot")
        elif c=="-": key("minus")
        else: key(c)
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
typ("net dhcp\n"); time.sleep(4)
typ("browser http://10.0.2.2:8080/\n"); time.sleep(9)
cap(tag+"-open")
key("esc"); time.sleep(2.0); cap(tag+"-closed")
print(open(log,errors="replace").read()[-350:])
p.kill()
