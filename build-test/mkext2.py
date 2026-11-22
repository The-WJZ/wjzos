#!/usr/bin/env python3
"""mkext2.py — 生成一个只读测试用的 ext2 磁盘映像

本机没有 mkfs.ext2, 所以这里手写一个最小但**合法**的 ext2:
    · 1024 字节块, 8192 块 (8MB), 128 个 inode, rev1
    · 布局: boot(0) | super(1) | GDT(2) | block bitmap(3) | inode bitmap(4)
            | inode table(5..20) | 数据块(21..)
    · 内容: /hello.txt  /readme.md  /sub/notes.txt

给 WJZKernel 的 ext2.c 用, 也方便用 debugfs/linux 复核。
"""

import os
import struct
import sys

BS = 1024
BLOCKS = 8192
INODES = 128
IPG = 128
INODE_SIZE = 128

BOOT = 0
SUPER = 1
GDT = 2
BBM = 3
IBM = 4
ITABLE = 5
ITABLE_BLKS = (INODES * INODE_SIZE + BS - 1) // BS      # 16 块
DATA = ITABLE + ITABLE_BLKS                             # 21

HELLO_TXT = (
    "hello from ext2!\n"
    "这个文件不是 initrd 解出来的, 是从 virtio-blk 磁盘上读的。\n"
    "断电重启之后它还在, 这就和 ramfs 不一样了。\n"
)
README_MD = (
    "# WJZOS 磁盘测试\n"
    "\n"
    "这个 ext2 映像是 mkext2.py 手写出来的, 块大小 1024, 单块组。\n"
    "目录里有三个文件和一个子目录, 用来验证:\n"
    "  - 目录遍历 (ls)\n"
    "  - 路径解析 (cat /mnt/sub/notes.txt)\n"
    "  - 直接块 + 间接块读取\n"
)
NOTES = (
    "sub/notes.txt: 子目录里的文件, 用来验证路径解析不是只认一层。\n"
)

ino = {
    "root": 2,
    "hello": 3,
    "readme": 4,
    "sub": 5,
    "notes": 6,
}


def dir_entry(name, ino_num, rec_len, ftype=0):
    nb = name.encode()
    body = struct.pack("<IHBB", ino_num, rec_len, len(nb), ftype) + nb
    body += b"\x00" * (rec_len - len(body))
    return body


def pack_dir(entries):
    """entries: [(name, ino, is_dir)]; 生成正好 BS 字节的目录块"""
    out = b""
    all_ents = [(".", ino["root"], True), ("..", ino["root"], True)] + entries
    for i, (name, num, is_dir) in enumerate(all_ents):
        nb_len = len(name.encode())
        need = 8 + nb_len
        need = (need + 3) & ~3
        if i == len(all_ents) - 1:
            rec = BS - len(out)
        else:
            rec = need
        out += dir_entry(name, num, rec, 2 if is_dir else 1)
    assert len(out) == BS, len(out)
    return out


def inode(mode, size, blocks, links=1):
    """128 字节 ext2 inode"""
    blk = list(blocks) + [0] * (15 - len(blocks))
    return struct.pack(
        "<HHIIIIIHHIII" + "I" * 15 + "IIII" + "12x",
        mode,          # i_mode
        0,             # i_uid
        size,          # i_size
        0, 0, 0, 0,    # atime ctime mtime dtime
        0,             # i_gid
        links,         # i_links_count
        max(1, (size + BS - 1) // BS),   # i_blocks (512B 单位, 近似即可)
        0,             # i_flags
        0,             # i_osd1
        *blk,          # i_block[15]
        0,             # i_generation
        0,             # i_file_acl
        0,             # i_size_high
        0,             # i_faddr
    )              # 末尾 12 字节 osd2 留 0, 正好凑满 128


INO_APP = 7


def main():
    out_path = sys.argv[1] if len(sys.argv) > 1 else "testdisk.ext2"

    # 可选: 把编好的用户态 ELF 塞进磁盘, 验证 "run /mnt/xxx.elf"
    app_path = sys.argv[2] if len(sys.argv) > 2 else None
    app = b""
    if app_path and os.path.exists(app_path):
        with open(app_path, "rb") as f:
            app = f.read()
    app_blocks = (len(app) + BS - 1) // BS if app else 0
    if app_blocks > 12:
        sys.exit("ELF 太大: %d 块 (只支持 12 个直接块)" % app_blocks)

    used_blocks = DATA + 4 + app_blocks     # 已用到块 0 .. used_blocks-1

    img = bytearray(BS * BLOCKS)

    # ── 超级块 (块 1) ──
    sb = struct.pack(
        "<IIIIIIIIIIIIIHHHHHHIIIIHHII",
        INODES,              # s_inodes_count
        BLOCKS,              # s_blocks_count
        0,                   # s_r_blocks_count
        BLOCKS - used_blocks,   # s_free_blocks_count (块 0..used-1 已用)
        INODES - 6,          # s_free_inodes_count
        1,                   # s_first_data_block (1KB 块)
        0,                   # s_log_block_size → 1024
        0,                   # s_log_frag_size
        BLOCKS,              # s_blocks_per_group
        BLOCKS,              # s_frags_per_group
        IPG,                 # s_inodes_per_group
        0, 0,                # mtime wtime
        0, 0xFFFF,           # mnt_count max_mnt_count
        0xEF53,              # magic
        1,                   # state = VALID
        1,                   # errors = continue
        0,                   # minor_rev_level
        0, 0,                # lastcheck checkinterval
        0,                   # creator_os = linux
        1,                   # rev_level = 1 (有 inode_size / first_ino)
        0, 0,                # def_resuid def_resgid
        11,                  # first_ino
        INODE_SIZE,          # inode_size
    )
    img[SUPER * BS:SUPER * BS + len(sb)] = sb

    # ── 块组描述符 (块 2) ──
    gd = struct.pack("<IIIHHH", BBM, IBM, ITABLE,
                     BLOCKS - DATA - 5, INODES - 6, 2)
    img[GDT * BS:GDT * BS + len(gd)] = gd

    # ── 位图 ──
    # 1KB 块时 first_data_block = 1, 标准 ext2 的块位图里 bit0 对应**块 1**,
    # 块 0 (boot) 不在位图里。之前按 bit0=块 0 置位, 内核的分配器就会
    # 认为块 26 (装着 app.elf) 是空闲的, 一写就踩掉数据。
    bbm = img[BBM * BS:(BBM + 1) * BS]
    for b in range(1, used_blocks):
        i = b - 1
        bbm[i // 8] |= 1 << (i % 8)
    img[BBM * BS:(BBM + 1) * BS] = bbm

    ibm = img[IBM * BS:(IBM + 1) * BS]
    used_inodes = 7 if app_blocks else 6
    for i in range(1, used_inodes + 1):
        ibm[(i - 1) // 8] |= 1 << ((i - 1) % 8)
    img[IBM * BS:(IBM + 1) * BS] = ibm

    # ── 数据块 ──
    root_blk = DATA             # 21
    hello_blk = DATA + 1        # 22
    readme_blk = DATA + 2       # 23
    sub_blk = DATA + 3          # 24
    notes_blk = DATA + 4        # 25
    app_blk = DATA + 5          # 26..

    root_ents = [
        ("hello.txt", ino["hello"], False),
        ("readme.md", ino["readme"], False),
        ("sub", ino["sub"], True),
    ]
    if app_blocks:
        root_ents.append(("app.elf", INO_APP, False))

    root = pack_dir(root_ents)
    img[root_blk * BS:(root_blk + 1) * BS] = root

    hello = HELLO_TXT.encode()
    img[hello_blk * BS:hello_blk * BS + len(hello)] = hello

    readme = README_MD.encode()
    img[readme_blk * BS:readme_blk * BS + len(readme)] = readme

    sub = pack_dir([("notes.txt", ino["notes"], False)])
    img[sub_blk * BS:(sub_blk + 1) * BS] = sub

    notes = NOTES.encode()
    img[notes_blk * BS:notes_blk * BS + len(notes)] = notes

    # 用户态 ELF (可选): 分块放进去, 顺便验证多块文件读取
    app_blks = []
    if app_blocks:
        for i in range(app_blocks):
            blk = app_blk + i
            chunk = app[i * BS:(i + 1) * BS]
            img[blk * BS:blk * BS + len(chunk)] = chunk
            app_blks.append(blk)

    # ── inode 表 ──
    def put_inode(num, data):
        off = ITABLE * BS + (num - 1) * INODE_SIZE
        img[off:off + len(data)] = data

    put_inode(1, inode(0x8000, 0, []))                      # 保留
    put_inode(2, inode(0x41ED, BS, [root_blk], links=3))     # 目录 755
    put_inode(3, inode(0x81A4, len(hello), [hello_blk]))     # 普通文件 644
    put_inode(4, inode(0x81A4, len(readme), [readme_blk]))
    put_inode(5, inode(0x41ED, BS, [sub_blk], links=2))
    put_inode(6, inode(0x81A4, len(notes), [notes_blk]))
    if app_blocks:
        put_inode(INO_APP, inode(0x81ED, len(app), app_blks))   # 755 (可执行)

    # 数据块数超过 12 个才需要间接块, 这里所有文件都 < 1KB, 不涉及
    with open(out_path, "wb") as f:
        f.write(img)

    print("写出 %s: %d 字节 (%d 块 × %d)"
          % (out_path, len(img), BLOCKS, BS))
    print("  /hello.txt      %d 字节" % len(hello))
    print("  /readme.md      %d 字节" % len(readme))
    print("  /sub/notes.txt  %d 字节" % len(notes))


if __name__ == "__main__":
    main()
