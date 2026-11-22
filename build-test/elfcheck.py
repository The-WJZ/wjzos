"""检查 ELF 是否满足 multiboot2 加载条件 (GRUB / QEMU 能不能引导)"""
import struct
import sys

path = sys.argv[1] if len(sys.argv) > 1 else r"E:\wjzos\WJZKernel\WJZKernel.elf"
data = open(path, "rb").read()
assert data[:4] == b"\x7fELF"
e_entry = struct.unpack_from("<Q", data, 0x18)[0]
e_phoff = struct.unpack_from("<Q", data, 0x20)[0]
e_phentsize = struct.unpack_from("<H", data, 0x36)[0]
e_phnum = struct.unpack_from("<H", data, 0x38)[0]

print(f"入口 _start = {e_entry:#x}")
print(f"{'type':>4} {'offset':>10} {'vaddr':>12} {'paddr':>12} {'filesz':>10} {'memsz':>10} flags")
ok = True
for i in range(e_phnum):
    off = e_phoff + i * e_phentsize
    p_type, p_flags = struct.unpack_from("<II", data, off)
    p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align = struct.unpack_from(
        "<QQQQQQ", data, off + 8)
    print(f"{p_type:>4} {p_offset:>10} {p_vaddr:>12x} {p_paddr:>12x} {p_filesz:>10} {p_memsz:>10} {p_flags}")
    if p_type == 1 and p_paddr < 0x100000:
        ok = False
        print("  ! LOAD 段落在 1MB 以下, 会覆盖 BIOS/低端内存")

magic = struct.pack("<I", 0xE85250D6)
idx = data.find(magic, 0, 32768)
print()
if idx >= 0:
    print(f"multiboot2 头: 偏移 {idx} (在文件前 32KB 内 -> GRUB 能认)")
    arch, hlen, csum = struct.unpack_from("<III", data, idx + 4)
    total = arch + hlen + csum
    print(f"  architecture={arch} header_len={hlen} 校验和={'正确' if (total & 0xFFFFFFFF) == 0 else '错误!'}")
    # 遍历 tag, 打印类型
    p = idx + 16
    end = idx + hlen
    names = {0: "end", 1: "information request", 5: "framebuffer", 6: "mmap"}
    while p + 8 <= end:
        t, flags, size = struct.unpack_from("<HHI", data, p)
        print(f"  tag type={t}({names.get(t, '?')}) size={size}")
        if t == 5:
            w, h, d = struct.unpack_from("<III", data, p + 8)
            print(f"    请求 framebuffer {w}x{h}x{d}")
        if t == 0:
            break
        p += (size + 7) & ~7
else:
    ok = False
    print("!! 文件前 32KB 里找不到 multiboot2 magic, GRUB 不会认这个内核")

print("\n结论:", "看起来可以引导" if ok and idx >= 0 else "有问题")
