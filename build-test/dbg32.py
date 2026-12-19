import subprocess, time, os
QEMU=r"E:\toolchain\msys64\clang64\bin\qemu-system-x86_64.exe"
mb=32
log=r"E:\wjzos\build-test\dbg32.log"
try: os.remove(log)
except OSError: pass
p=subprocess.Popen([QEMU,"-M","q35,usb=on","-m",str(mb),"-cdrom",r"E:\wjzos\build-test\wjzos-initrd.iso",
    "-device","usb-kbd","-device","usb-tablet","-vga","std","-serial","file:"+log,"-no-reboot",
    "-monitor","none","-display","none","-qmp","tcp:127.0.0.1:4599,server,nowait"],
    stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
time.sleep(12)
import socket,json
s=socket.create_connection(("127.0.0.1",4599),5)
def cmd(o):
    s.sendall((json.dumps(o)+"\n").encode())
    time.sleep(1.0)
    return s.recv(65536).decode(errors="replace")
cmd({"execute":"qmp_capabilities"})
print(cmd({"execute":"screendump","arguments":{"filename":r"E:\wjzos\build-test\dbg32.ppm"}}))
s.close()
p.kill()
print("serial bytes:", os.path.getsize(log))
