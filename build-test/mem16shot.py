import subprocess, time, os, socket, json, struct, zlib
QEMU=r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
log="mem16shot.log"
try: os.remove(log)
except OSError: pass
p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m","16","-cdrom",r"E:\wjzos\build-test\wjzos-initrd.iso",
 "-device","usb-kbd","-vga","std","-serial","file:"+log,"-no-reboot","-display","none",
 "-qmp","tcp:127.0.0.1:4601,server,nowait"],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
t0=time.time()
while time.time()-t0<40:
    try: s=open(log,errors="replace").read()
    except OSError: s=""
    if "wjz@os:" in s: break
    time.sleep(1)
s=socket.create_connection(("127.0.0.1",4601),5); f=s.makefile("rw")
print(f.readline())
f.write(json.dumps({"execute":"qmp_capabilities"})+"\n"); f.flush(); f.readline()
def key(k):
    f.write(json.dumps({"execute":"send-key","arguments":{"keys":[{"type":"qcode","data":k}]}})+"\n"); f.flush(); f.readline(); time.sleep(0.12)
for ch in "mem": key(ch)
key("ret"); time.sleep(1.0)
def cap(name):
    f.write(json.dumps({"execute":"screendump","arguments":{"filename":name+".ppm"}})+"\n"); f.flush(); f.readline(); time.sleep(0.6)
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
    os.remove(name+".ppm"); print("saved",name+".png",w,h)
cap("mem16")
p.kill()
print(open(log,errors="replace").read()[-400:])
