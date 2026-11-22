"""读取 ELF64 段表, 打印各段大小 (排查 .bin 为什么变大)"""
import struct
import sys

path = sys.argv[1] if len(sys.argv) > 1 else r"E:\wjzos\WJZKernel\WJZKernel.elf"
with open(path, "rb") as f:
    data = f.read()

assert data[:4] == b"\x7fELF", "not ELF"
is64 = data[4] == 2
assert is64
e_shoff = struct.unpack_from("<Q", data, 0x28)[0]
e_shentsize = struct.unpack_from("<H", data, 0x3A)[0]
e_shnum = struct.unpack_from("<H", data, 0x3C)[0]
e_shstrndx = struct.unpack_from("<H", data, 0x3E)[0]

shstr_off = struct.unpack_from("<Q", data, e_shoff + e_shstrndx * e_shentsize + 0x18)[0]

rows = []
for i in range(e_shnum):
    off = e_shoff + i * e_shentsize
    name_off = struct.unpack_from("<I", data, off)[0]
    sh_type = struct.unpack_from("<I", data, off + 4)[0]
    sh_flags = struct.unpack_from("<Q", data, off + 8)[0]
    sh_addr = struct.unpack_from("<Q", data, off + 0x10)[0]
    sh_size = struct.unpack_from("<Q", data, off + 0x20)[0]
    end = data.index(b"\x00", shstr_off + name_off)
    name = data[shstr_off + name_off:end].decode()
    if sh_size:
        rows.append((sh_size, name, hex(sh_addr), sh_type, sh_flags))

rows.sort(reverse=True)
print(f"{'size':>10}  {'addr':>12}  name")
for size, name, addr, typ, flags in rows[:20]:
    print(f"{size:>10}  {addr:>12}  {name}")
total = sum(r[0] for r in rows)
alloc = sum(r[0] for r in rows if r[4] & 0x2)  # SHF_ALLOC
print(f"\n总共 {total} 字节, 其中 SHF_ALLOC {alloc} 字节")
