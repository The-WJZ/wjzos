#!/usr/bin/env python3
"""mkslots.py — 生成 ISO 里的 A/B 槽文件 (内核 8MB, initrd 4MB, slot 1 字节)

固定大小是关键: kernel 更新可能变大, 但 ISO 里给每个槽预留的空间不变,
bootslot.c 才能原地覆写。xorriso 对同样大小的文件布局稳定。
"""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
KERNEL = os.path.join(os.path.dirname(HERE), "WJZKernel", "WJZKernel.elf")
INITRD = os.path.join(HERE, "initrd.cpio")
OUT = os.path.join(HERE, "iso-tree", "boot")

K_SLOT = 8 * 1024 * 1024
I_SLOT = 32 * 1024 * 1024


def pad(src, dst, size):
    data = open(src, "rb").read()
    if len(data) > size:
        sys.exit("%s 是 %d 字节, 超过槽大小 %d" % (os.path.basename(src), len(data), size))
    with open(dst, "wb") as f:
        f.write(data)
        f.write(b"\0" * (size - len(data)))
    print(os.path.basename(dst), len(data), "->", size)


def main():
    os.makedirs(OUT, exist_ok=True)
    pad(KERNEL, os.path.join(OUT, "WJZKernel-a.elf"), K_SLOT)
    pad(KERNEL, os.path.join(OUT, "WJZKernel-b.elf"), K_SLOT)
    pad(INITRD, os.path.join(OUT, "initrd-a.cpio"), I_SLOT)
    pad(INITRD, os.path.join(OUT, "initrd-b.cpio"), I_SLOT)
    with open(os.path.join(OUT, "slot"), "wb") as f:
        f.write(b"a")
    print("slot = a")


if __name__ == "__main__":
    main()
