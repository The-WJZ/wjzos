import struct
d=open("WJZKernel.elf","rb").read()
u16=lambda o: struct.unpack_from("<H",d,o)[0]
u32=lambda o: struct.unpack_from("<I",d,o)[0]
u64=lambda o: struct.unpack_from("<Q",d,o)[0]
shoff=u64(0x28); shentsize=u16(0x3A); shnum=u16(0x3C); shstrndx=u16(0x3E)
def sec(i):
    o=shoff+i*shentsize
    return dict(name=u32(o),typ=u32(o+4),addr=u64(o+16),off=u64(o+24),size=u64(o+32),link=u32(o+40),entsize=u64(o+56))
secs=[sec(i) for i in range(shnum)]
sym=[s for s in secs if s["typ"]==2][0]
st=secs[sym["link"]]["off"]
def n(o):
    e=d.index(b"\0",st+o); return d[st+o:e].decode()
data=sym["off"]; cnt=sym["size"]//sym["entsize"]
items=[]
for k in range(cnt):
    o=data+k*24
    items.append((u64(o+16), n(u32(o)), u16(o+6)))
items.sort(reverse=True)
for size,name,shn in items[:20]:
    print("%8.1f KB  %-40s shn=%d"%(size/1024,name,shn))
