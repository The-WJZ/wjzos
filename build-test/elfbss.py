"""列出 .bss 里最大的符号 (排查 18MB BSS 的来源)"""
import struct
import sys

path = sys.argv[1] if len(sys.argv) > 1 else r"E:\wjzos\WJZKernel\WJZKernel.elf"
with open(path, "rb") as f:
    data = f.read()

e_shoff = struct.unpack_from("<Q", data, 0x28)[0]
e_shentsize = struct.unpack_from("<H", data, 0x3A)[0]
e_shnum = struct.unpack_from("<H", data, 0x3C)[0]
e_shstrndx = struct.unpack_from("<H", data, 0x3E)[0]
shstr_off = struct.unpack_from("<Q", data, e_shoff + e_shstrndx * e_shentsize + 0x18)[0]

sections = []
for i in range(e_shnum):
    off = e_shoff + i * e_shentsize
    name_off = struct.unpack_from("<I", data, off)[0]
    end = data.index(b"\x00", shstr_off + name_off)
    name = data[shstr_off + name_off:end].decode()
    sh_size = struct.unpack_from("<Q", data, off + 0x20)[0]
    sh_offset = struct.unpack_from("<Q", data, off + 0x18)[0]
    sh_link = struct.unpack_from("<I", data, off + 0x28)[0]
    sh_entsize = struct.unpack_from("<Q", data, off + 0x38)[0]
    sections.append(dict(name=name, size=sh_size, off=sh_offset, link=sh_link, ent=sh_entsize))

bss_idx = None
sym_idx = None
for i, s in enumerate(sections):
    if s["name"] == ".bss":
        bss_idx = i
    if s["name"] == ".symtab":
        sym_idx = i

if sym_idx is None or bss_idx is None:
    print("没有符号表或 .bss")
    sys.exit(0)

s = sections[sym_idx]
strtab = sections[s["link"]]
n = s["size"] // 24
rows = []
for k in range(n):
    off = s["off"] + k * 24
    st_name, st_info, st_other, st_shndx = struct.unpack_from("<IBBH", data, off)
    st_value, st_size = struct.unpack_from("<QQ", data, off + 8)
    if st_shndx != bss_idx or st_size == 0:
        continue
    end = data.index(b"\x00", strtab["off"] + st_name)
    name = data[strtab["off"] + st_name:end].decode()
    rows.append((st_size, name))

rows.sort(reverse=True)
print(f"=== .bss 最大符号 (共 {len(rows)} 个) ===")
for size, name in rows[:25]:
    print(f"{size:>10}  {name}")
print(f"\n.bss 符号合计 {sum(r[0] for r in rows)} 字节")
