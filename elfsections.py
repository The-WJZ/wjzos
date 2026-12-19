import struct
d=open("WJZKernel.elf","rb").read()
e_shoff=struct.unpack_from("<Q",d,0x28)[0]
e_shentsize=struct.unpack_from("<H",d,0x3A)[0]
e_shnum=struct.unpack_from("<H",d,0x3C)[0]
e_shstrndx=struct.unpack_from("<H",d,0x3E)[0]
def sh(i):
    o=e_shoff+i*e_shentsize
    name,typ,flags,addr,off,size=struct.unpack_from("<IIQQQQ",d,o)
    return name,typ,flags,addr,off,size
stro=sh(e_shstrndx)[4]
def sname(n):
    e=d.index(b"\0",stro+n); return d[stro+n:e].decode()
rows=[]
for i in range(e_shnum):
    n,t,f,a,o,s=sh(i)
    rows.append((s,sname(n),a))
rows.sort(reverse=True)
print("total file",len(d))
for s,n,a in rows[:14]:
    print("%9.2f KB  %-20s @%x"%(s/1024,n,a))
