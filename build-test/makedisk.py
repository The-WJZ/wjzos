import os, sys

img = r"E:\wjzos\build-test\disk64.img"
elf = r"E:\wjzos\WJZKernel\WJZKernel.elf"
LBA = 64

data = open(elf, "rb").read()
size = len(data)

with open(img, "wb") as f:
    f.truncate(64 * 1024 * 1024)
    f.seek(LBA * 512)
    f.write(data)
    # 尾部补齐到整扇区
    pad = (-size) % 512
    if pad:
        f.write(b"\0" * pad)

sectors = (size + 511) // 512
print("size=%d sectors=%d end_lba=%d" % (size, sectors, LBA + sectors))
