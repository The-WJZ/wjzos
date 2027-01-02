import struct
d=open("WJZKernel.elf","rb").read()
u16=lambda o: struct.unpack_from("<H",d,o)[0]
u32=lambda o: struct.unpack_from("<I",d,o)[0]
u64=lambda o: struct.unpack_from("<Q",d,o)[0]
shoff=u64(0x28); shentsize=u16(0x3A); shnum=u16(0x3C); shstrndx=u16(0x3E)
def sec(i):
    o=shoff+i*shentsize
    return dict(name=u32(o),typ=u32(o+4),flags=u64(o+8),addr=u64(o+16),off=u64(o+24),size=u64(o+32),link=u32(o+40),info=u32(o+44),align=u64(o+48),entsize=u64(o+56))
secs=[sec(i) for i in range(shnum)]
stro=secs[shstrndx]["off"]
def nm(n):
    e=d.index(b"\0",stro+n); return d[stro+n:e].decode()
for i,s in enumerate(secs): s["nm"]=nm(s["name"])
sym=None
for s in secs:
    if s["typ"]==2: sym=s
data=sym["off"]; n=sym["size"]//sym["entsize"]
items=[]
for k in range(n):
    o=data+k*24
    name=u32(o); info=d[o+4]; shndx=u16(o+6); value=u64(o+8); size=u64(o+16)
    items.append((size,nm(name),shndx,info,value))
items.sort(reverse=True)
print("top symbols:")
for size,name,shndx,info,value in items[:25]:
    secname=secs[shndx]["nm"] if shndx and shndx<len(secs) else "?"
    print("%9.1f KB  %-34s %s @%x"%(size/1024,name,secname,value))
tot={}
for size,name,shndx,info,value in items:
    if shndx and shndx<len(secs):
        tot[secs[shndx]["nm"]]=tot.get(secs[shndx]["nm"],0)+size
print()
for k,v in sorted(tot.items(),key=lambda x:-x[1])[:8]: print("%9.1f KB %s"%(v/1024,k))
