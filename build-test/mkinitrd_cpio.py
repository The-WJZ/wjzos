#!/usr/bin/env python3
"""
mkinitrd_cpio.py — 把目录打成 cpio "newc" (SVR4 portable, 无 CRC)

这台机器上没有 cpio 命令, 所以自己写一份 —— 格式很短, 不值得为此装包。

用法: python mkinitrd_cpio.py <源目录> <输出文件>
"""
import os
import stat
import sys

MAGIC = "070701"


def entry(name: str, mode: int, data: bytes, ino: int) -> bytes:
    namesize = len(name) + 1
    fields = [
        ino, mode, 0, 0, 1, 0, len(data),
        0, 0, 0, 0, namesize, 0,
    ]
    header = MAGIC + "".join("%08X" % f for f in fields)
    assert len(header) == 110, len(header)

    out = header.encode() + name.encode() + b"\0"
    pad = (-len(out)) % 4          # 名字补齐到 4 字节
    out += b"\0" * pad
    out += data
    out += b"\0" * ((-len(data)) % 4)
    return out


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2

    root, outfile = sys.argv[1], sys.argv[2]
    if not os.path.isdir(root):
        print("源目录不存在: %s" % root)
        return 1

    chunks = []
    ino = 1

    # 先根目录自己
    chunks.append(entry(".", stat.S_IFDIR | 0o755, b"", ino))
    ino += 1

    names = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames.sort()
        filenames.sort()
        rel = os.path.relpath(dirpath, root)
        base = "." if rel == "." else "./" + rel.replace(os.sep, "/")
        if base != ".":
            names.append((base, dirpath, True))
        for f in filenames:
            p = os.path.join(dirpath, f)
            names.append((base + "/" + f, p, False))

    for name, path, is_dir in names:
        if is_dir:
            chunks.append(entry(name, stat.S_IFDIR | 0o755, b"", ino))
        else:
            with open(path, "rb") as fh:
                data = fh.read()
            perm = 0o755 if (os.stat(path).st_mode & 0o111) else 0o644
            chunks.append(entry(name, stat.S_IFREG | perm, data, ino))
            print("  %-32s %8d 字节" % (name, len(data)))
        ino += 1

    # 结尾: 名字叫 TRAILER!!!, 没有内容
    chunks.append(entry("TRAILER!!!", 0, b"", 0))

    blob = b"".join(chunks)
    with open(outfile, "wb") as fh:
        fh.write(blob)

    print("\n写出 %s (%d 字节)" % (outfile, len(blob)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
