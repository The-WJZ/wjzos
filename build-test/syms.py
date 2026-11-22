import struct
data = open(r"E:\wjzos\WJZKernel\WJZKernel.elf","rb").read()
e_shoff = struct.unpack_from("<Q", data, 0x28)[0]
e_shentsize = struct.unpack_from("<H", data, 0x3A)[0]
e_shnum = struct.unpack_from("<H", data, 0x3C)[0]
e_shstrndx = struct.unpack_from("<H", data, 0x3E)[0]
shstr = struct.unpack_from("<Q", data, e_shoff + e_shstrndx*e_shentsize + 0x18)[0]
secs=[]
for i in range(e_shnum):
    off = e_shoff + i*e_shentsize
    no = struct.unpack_from("<I", data, off)[0]
    end = data.index(b"\x00", shstr+no)
    secs.append(dict(name=data[shstr+no:end].decode(), off=struct.unpack_from("<Q",data,off+0x18)[0],
                     size=struct.unpack_from("<Q",data,off+0x20)[0],
                     link=struct.unpack_from("<I",data,off+0x28)[0],
                     addr=struct.unpack_from("<Q",data,off+0x10)[0],
                     type=struct.unpack_from("<I",data,off+4)[0]))
sym=[s for s in secs if s["name"]==".symtab"][0]
strt=secs[sym["link"]]
want={"_end","_bss_start","_bss_end","_heap_start","_heap_end","_text_start","_rodata_end","_data_end"}
for k in range(sym["size"]//24):
    o=sym["off"]+k*24
    nm,info,other,shndx=struct.unpack_from("<IBBH",data,o)
    val,size=struct.unpack_from("<QQ",data,o+8)
    e=data.index(b"\x00", strt["off"]+nm)
    name=data[strt["off"]+nm:e].decode()
    if name in want:
        print(f"{name:14} = {val:#x}  size={size:#x}")
print("\n段:")
for s in secs:
    if s["name"] in (".text",".rodata",".data",".bss",".heap"):
        print(f"{s['name']:10} addr={s['addr']:#x} size={s['size']:#x} type={s['type']}")
