#!/usr/bin/env python3
"""ext2read.py — 从 ext2 镜像里取出一个文件 (只读, 支持直接/一级/二级间接)

用法: python ext2read.py <img> <path-in-image> <out-file>
打印 inode 信息、大小、sha256。
"""
import hashlib
import struct
import sys


class Ext2:
    def __init__(self, path):
        self.f = open(path, "rb")
        sb = self.f.read(2048)[1024:2048]
        (self.inodes_count, self.blocks_count, _r, self.free_blocks,
         self.free_inodes, self.first_data, self.log_bs, _lf, self.bpg,
         self.blocks_per_group, self.inodes_per_group) = struct.unpack_from(
            "<11I", sb, 0)
        self.bs = 1024 << self.log_bs
        rev = struct.unpack_from("<I", sb, 76)[0]
        self.inode_size = struct.unpack_from("<H", sb, 88)[0] if rev >= 1 else 128
        gd_off = (self.first_data + 1) * self.bs
        self.f.seek(gd_off)
        gd = self.f.read(32)
        (self.bg_block_bitmap, self.bg_inode_bitmap, self.bg_inode_table,
         self.bg_free_blocks, self.bg_free_inodes, _u, _a) = struct.unpack(
            "<7I", gd[:28])

    def block(self, n):
        self.f.seek(n * self.bs)
        return self.f.read(self.bs)

    def inode(self, ino):
        off = self.bg_inode_table * self.bs + (ino - 1) * self.inode_size
        self.f.seek(off)
        raw = self.f.read(self.inode_size)
        mode, _uid, size = struct.unpack_from("<HHI", raw, 0)
        blocks = list(struct.unpack_from("<15I", raw, 40))
        return {"mode": mode, "size": size, "blocks": blocks}

    def block_map(self, ino, lblk):
        b = ino["blocks"]
        if lblk < 12:
            return b[lblk]
        per = self.bs // 4
        if lblk < 12 + per:
            t = struct.unpack("<%dI" % per, self.block(b[12]))
            return t[lblk - 12]
        lblk -= 12 + per
        if lblk >= per * per:
            return 0
        l1 = struct.unpack("<%dI" % per, self.block(b[13]))
        l2 = struct.unpack("<%dI" % per, self.block(l1[lblk // per]))
        return l2[lblk % per]

    def lookup(self, path):
        parts = [p for p in path.split("/") if p]
        ino = 2
        for name in parts:
            cur = self.inode(ino)
            data = self.read(cur, cur["size"])
            off = 0
            found = 0
            while off + 8 <= len(data):
                inum, rec, nl = struct.unpack_from("<IHB", data, off)
                if rec < 8:
                    break
                nm = data[off + 8:off + 8 + nl].decode("utf-8", "replace")
                if inum and nm == name:
                    found = inum
                    break
                off += rec
            if not found:
                raise KeyError(name)
            ino = found
        return ino

    def read(self, it, size):
        out = bytearray()
        for lblk in range((size + self.bs - 1) // self.bs):
            p = self.block_map(it, lblk)
            out += self.block(p) if p else b"\0" * self.bs
        return bytes(out[:size])


def main():
    img, path, out = sys.argv[1], sys.argv[2], sys.argv[3]
    fs = Ext2(img)
    ino = fs.lookup(path)
    it = fs.inode(ino)
    data = fs.read(it, it["size"])
    with open(out, "wb") as f:
        f.write(data)
    print("inode=%d size=%d blocks_in_inode=%s" % (ino, len(data), it["blocks"][:15]))
    print("sha256=%s" % hashlib.sha256(data).hexdigest())
    print("free_blocks sb=%d gd=%d" % (fs.free_blocks, fs.bg_free_blocks))


if __name__ == "__main__":
    main()
