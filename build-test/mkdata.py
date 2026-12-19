#!/usr/bin/env python3
"""mkdata.py — 生成 64MB ext2 持久化数据盘 (UTM 第二块盘, /mnt)

4KB 块, 单块组: 16384 块, 512 inode. 空根目录, 内核挂载后自己建文件。
布局: 块0(超级块在1024) | GDT 1 | 块位图 2 | inode位图 3 | inode表 4..19 | 根目录 20
"""
import struct, sys

BS = 4096
BLOCKS = 16384          # 64MB
INODES = 512
IPG = 512
INODE_SIZE = 128
ITABLE_BLKS = (INODES * INODE_SIZE + BS - 1) // BS   # 16
GDT = 1
BBM = 2
IBM = 3
ITABLE = 4
DATA = ITABLE + ITABLE_BLKS                          # 20


def dir_entry(name, ino, rec_len, ftype):
    nb = name.encode()
    body = struct.pack("<IHBB", ino, rec_len, len(nb), ftype) + nb
    body += b"\0" * (rec_len - len(body))
    return body


def root_block():
    a = dir_entry(".", 2, 12, 2)
    b = dir_entry("..", 2, BS - 12, 2)
    return a + b


def main(out):
    img = bytearray(BS * BLOCKS)
    used = DATA + 1

    sb = struct.pack(
        "<IIIIIIIIIIIIIHHHHHHIIIIHHII",
        INODES, BLOCKS, 0, BLOCKS - used, INODES - 11,
        0, 2, 2, BLOCKS, BLOCKS, IPG, 0, 0,
        0, 0xFFFF, 0xEF53, 1, 1, 0, 0, 0, 0,
        1, 0, 0, 11, INODE_SIZE,
    )
    img[1024:1024 + len(sb)] = sb

    gd = struct.pack("<IIIHHH", BBM, IBM, ITABLE,
                     BLOCKS - used, INODES - 11, 1)
    img[GDT * BS:GDT * BS + len(gd)] = gd

    # 块位图: 0..used-1 已用
    for b in range(used):
        img[BBM * BS + b // 8] |= 1 << (b % 8)
    # inode 位图: 1..10 保留 (bit0..9), 根 inode 2 已含在内
    for i in range(10):
        img[IBM * BS + i // 8] |= 1 << (i % 8)

    # 根 inode (inode 2, 表内索引 1)
    ino = struct.pack(
        "<HHIIIIIHHIII" + "I" * 15 + "IIII" + "12x",
        0x41ED, 0, BS, 0, 0, 0, 0, 0, 2, 8, 0, 0,
        DATA, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0,
    )
    off = ITABLE * BS + 1 * INODE_SIZE
    img[off:off + len(ino)] = ino

    img[DATA * BS:(DATA + 1) * BS] = root_block()

    with open(out, "wb") as f:
        f.write(img)
    print("wrote", out, len(img), "bytes; free blocks", BLOCKS - used)


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "wjzos-data.ext2")
