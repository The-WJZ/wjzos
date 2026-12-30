#!/usr/bin/env python3
"""Convert WJZKernel.elf (ELF64) to a 32-bit ELF container for QEMU -kernel.

The kernel is a 64-bit long-mode kernel, but QEMU's multiboot1 loader only
accepts ELF32. All PT_LOAD segments sit below 4GB and start with 32-bit boot
code, so wrapping the same bytes in an EM_386 ELF32 header is enough.
"""
import struct, sys

src, dst = sys.argv[1], sys.argv[2]
data = bytearray(open(src, 'rb').read())
eh = struct.unpack_from('<16sHHIQQQIHHHHHH', data, 0)
assert eh[0][:4] == b'\x7fELF' and eh[0][4] == 2, 'need ELF64 input'
e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags, e_ehsize, e_phentsize, e_phnum = eh[1:11]
segs = []
for i in range(e_phnum):
    ph = struct.unpack_from('<IIQQQQQQ', data, e_phoff + i * e_phentsize)
    p_type, p_flags, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align = ph
    if p_type == 1 and p_memsz > 0:
        assert max(p_offset, p_vaddr, p_paddr) < 0x100000000 and max(p_filesz, p_memsz) < 0x100000000
        segs.append((p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align))

first_off = min(s[0] for s in segs)
phoff = 52
assert phoff + 32 * len(segs) <= first_off, 'ELF32 headers overlap first segment'
out = bytearray(data)
out[:first_off] = b'\x00' * first_off
ident = bytearray(eh[0])
ident[4] = 1  # ELFCLASS32
out[0:52] = struct.pack('<16sHHIIIIIHHHHHH', bytes(ident), 2, 3, 1, e_entry,
                        phoff, 0, 0, 52, 32, len(segs), 0, 0, 0)
for i, (off, vaddr, paddr, filesz, memsz, flags, align) in enumerate(segs):
    struct.pack_into('<IIIIIIII', out, phoff + i * 32,
                     1, off, vaddr, paddr, filesz, memsz, flags, align)
end = max(s[0] + s[3] for s in segs)
open(dst, 'wb').write(out[:end])
print('wrote', dst, end, 'bytes, segments', len(segs), 'entry', hex(e_entry), 'mb1@', out.find(struct.pack('<I', 0x1BADB002)))