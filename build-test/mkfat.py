"""mkfat.py — 纯 Python 生成 FAT16 镜像 (给 ISO 的 EFI 系统分区用)

用法: python mkfat.py <输出.img> <大小MB> <目录1> [目录2 ...]
把若干磁盘目录合并成一棵树写进镜像 (含子目录; 8.3 放不下的文件名用 LFN)。

本机没有 mkfs.vfat/mtools, 所以按 Microsoft FAT 规范写一个最小实现:
  - 512 字节扇区; 簇大小按镜像大小选, 保证总簇数落在 FAT16 区间 (>= 4085)
  - 1 个保留扇区, 2 份 FAT, 512 个根目录项
  - 每个文件/目录一条连续簇链, 不做删除
"""
import os, struct, sys, time

SECTOR = 512
ROOT_ENTRIES = 512


def pick_spc(total_bytes):
    """每簇扇区数 (2 的幂), 让总簇数 >= 4200 以落在 FAT16 区间"""
    for spc in (1, 2, 4, 8, 16, 32, 64):
        n = (total_bytes - 2 * ROOT_ENTRIES * 32) // (spc * SECTOR)
        if n >= 4200:
            return spc
    return 1


def fat_time():
    t = time.localtime()
    tsec = (t.tm_sec // 2) | (t.tm_min << 5) | (t.tm_hour << 11)
    tdate = ((t.tm_year - 1980) << 9) | (t.tm_mon << 5) | t.tm_mday
    return tsec, tdate


SHORT_OK = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'()-@^_`{}~")


def is_short_ok(name):
    """name 已是全大写; 判断能否直接当 8.3 短名"""
    base, sep, ext = name.rpartition(".")
    if not sep:
        base, ext = name, ""
    if not base or len(base) > 8 or len(ext) > 3:
        return False
    return all(c in SHORT_OK for c in name)


def short_char(c):
    """短名允许的字符; 非 ASCII 一律丢掉, 否则 encode 后不是 11 字节"""
    return c if c in SHORT_OK else ""



def lfn_checksum(short11):
    s = 0
    for b in short11:
        s = (((s & 1) << 7) + (s >> 1) + b) & 0xFF
    return s


def clean_char(c):
    """LFN 里的字符只用于显示, 这里只挡控制字符"""
    return ord(c) >= 0x20 and c not in '"*/:<>?\\|'


class Node:
    __slots__ = ("name", "children", "data")

    def __init__(self, name, data=None, children=None):
        self.name = name
        self.data = data
        self.children = children   # list = 目录, None = 文件


def build_fat16(root_children, total_bytes):
    spc = pick_spc(total_bytes)
    cluster_bytes = spc * SECTOR
    reserved, nfats = 1, 2
    root_secs = ROOT_ENTRIES * 32 // SECTOR

    # 定 FAT 尺寸: 簇数越多 FAT 越大, 迭代到稳定
    nclusters = (total_bytes // SECTOR - reserved - root_secs) // (spc + 1)
    while True:
        fat_secs = ((nclusters + 2) * 2 + SECTOR - 1) // SECTOR
        data_secs = total_bytes // SECTOR - reserved - nfats * fat_secs - root_secs
        c = data_secs // spc
        if ((c + 2) * 2 + SECTOR - 1) // SECTOR <= fat_secs:
            nclusters = c
            break
        nclusters = c
    total_secs = reserved + nfats * fat_secs + root_secs + nclusters * spc

    fat = bytearray(fat_secs * SECTOR)
    fat[0:4] = b"\xF8\xFF\xFF\xFF"
    data = bytearray(nclusters * cluster_bytes)
    data_start = (reserved + nfats * fat_secs + root_secs) * SECTOR
    next_cluster = 2
    now_t, now_d = fat_time()

    def alloc(payload):
        nonlocal next_cluster
        n = (len(payload) + cluster_bytes - 1) // cluster_bytes
        if n == 0:
            return 0
        if next_cluster - 2 + n > nclusters:
            raise SystemExit("mkfat: 镜像装不下, 把大小调大")
        first = next_cluster
        for i in range(n):
            c = first + i
            off = (c - 2) * cluster_bytes
            chunk = payload[i * cluster_bytes:(i + 1) * cluster_bytes]
            data[off:off + len(chunk)] = chunk
            struct.pack_into("<H", fat, c * 2, 0xFFFF if i == n - 1 else c + 1)
        next_cluster += n
        return first

    def entry(short11, attr, cluster, size):
        # 32 字节: 名 11 | 属性 1 | NTRes 1 | 创建时间十分之一 1 | 创建时间 2 | 创建日期 2
        #          | 最后访问日期 2 | 簇号高字 2 | 写入时间 2 | 写入日期 2 | 簇号低字 2 | 大小 4
        assert len(short11.encode("ascii")) == 11, "短名必须是 11 字节 ASCII: %r" % short11
        return (short11.encode("ascii") + bytes([attr]) + b"\x00\x00"
                + struct.pack("<HHHHHHH", now_t, now_d, now_d, 0, now_t, now_d, cluster)
                + struct.pack("<I", size))

    def named_records(node, attr, cluster, size, used):
        """返回 (目录项字节)。used 是同一目录里已用掉的短名集合"""
        up = node.name.upper()
        # 只有"本身就是全大写 8.3"才省掉 LFN; 否则(小写/超长/非 ASCII)都要写,
        # 否则 boot/grub/grub.cfg 这类小写名在 FAT 里会变成大写, 大小写丢失。
        if is_short_ok(up) and node.name == up:
            base, sep, ext = up.rpartition(".")
            if not sep:
                base, ext = up, ""
            short = base.ljust(8) + ext.ljust(3)
            used.add(short)
            return entry(short, attr, cluster, size)

        base, sep, ext = node.name.rpartition(".")
        if not sep:
            base, ext = node.name, ""
        # 短名只许 ASCII: 中文/全角等字符在这里被丢掉, 显示名交给 LFN
        b = "".join(short_char(c) for c in base.upper())[:8] or "FILE"
        ex = "".join(short_char(c) for c in ext.upper())[:3]
        n = 0
        while True:
            if n == 0 and len(b) <= 8:
                sb = b                      # 名字本身放得下, 先不加 ~N
            else:
                tail = "~%d" % max(n, 1)
                sb = b[:8 - len(tail)] + tail
            short = sb.ljust(8) + ex.ljust(3)
            if short not in used:
                break
            n += 1
        used.add(short)
        cs = lfn_checksum(short.encode("ascii"))

        u = node.name + "\x00"
        chars = [ord(c) for c in u]
        while len(chars) % 13:
            chars.append(0xFFFF)
        nparts = len(chars) // 13
        recs = bytearray()
        for i in range(nparts, 0, -1):
            part = chars[(i - 1) * 13:i * 13]
            r = bytearray(32)
            r[0] = i | (0x40 if i == nparts else 0)
            struct.pack_into("<5H", r, 1, *part[0:5])
            r[11] = 0x0F
            r[12] = 0
            r[13] = cs
            struct.pack_into("<6H", r, 14, *part[5:11])
            struct.pack_into("<H", r, 26, 0)
            struct.pack_into("<2H", r, 28, *part[11:13])
            recs += r
        return bytes(recs) + entry(short, attr, cluster, size)

    def dir_size(children):
        """目录内容的字节数 (只取决于子项名字, 与簇号无关, 所以能先算)"""
        used = set()
        return 64 + sum(len(named_records(ch, 0, 2, 0, used)) for ch in children)

    def dir_payload(children, self_cluster):
        # 先给自己占住簇 (内容稍后回填), 再递归分配子项, 这样 first 才对得上
        n = (dir_size(children) + cluster_bytes - 1) // cluster_bytes
        got = alloc(bytes(n * cluster_bytes))
        assert got == self_cluster
        off = (self_cluster - 2) * cluster_bytes
        out = bytearray()
        out += entry(".          ", 0x10, self_cluster, 0)
        out += entry("..         ", 0x10, 0, 0)
        used = set()
        for ch in children:
            if ch.children is not None:
                first = next_cluster
                payload = dir_payload(ch.children, first)
                out += named_records(ch, 0x10, first, 0, used)
            else:
                got = alloc(ch.data)
                out += named_records(ch, 0x20, got, len(ch.data), used)
        data[off:off + len(out)] = out
        return bytes(out)

    root = bytearray(ROOT_ENTRIES * 32)
    off = 0
    used = set()
    for ch in root_children:
        if ch.children is not None:
            first = next_cluster
            dir_payload(ch.children, first)
            rec = named_records(ch, 0x10, first, 0, used)
        else:
            got = alloc(ch.data)
            rec = named_records(ch, 0x20, got, len(ch.data), used)
        root[off:off + len(rec)] = rec
        off += len(rec)
    if off > len(root):
        raise SystemExit("mkfat: 根目录项超过 %d 个" % ROOT_ENTRIES)

    bs = bytearray(SECTOR)
    bs[0:3] = b"\xEB\x3C\x90"
    bs[3:11] = b"MSWIN4.1"
    struct.pack_into("<H", bs, 11, SECTOR)
    bs[13] = spc
    struct.pack_into("<H", bs, 14, reserved)
    bs[16] = nfats
    struct.pack_into("<H", bs, 17, ROOT_ENTRIES)
    struct.pack_into("<H", bs, 19, total_secs if total_secs < 65536 else 0)
    bs[21] = 0xF8
    struct.pack_into("<H", bs, 22, fat_secs)
    struct.pack_into("<H", bs, 24, 63)
    struct.pack_into("<H", bs, 26, 255)
    struct.pack_into("<I", bs, 28, 0)
    struct.pack_into("<I", bs, 32, total_secs if total_secs >= 65536 else 0)
    bs[36] = 0x80
    bs[38] = 0x29
    struct.pack_into("<I", bs, 39, int(time.time()) & 0xFFFFFFFF)
    bs[43:54] = b"EFI SYSTEM "
    bs[54:62] = b"FAT16   "
    bs[510:512] = b"\x55\xAA"

    img = bytearray(total_secs * SECTOR)
    img[0:SECTOR] = bs
    f1 = reserved * SECTOR
    img[f1:f1 + len(fat)] = fat
    img[f1 + len(fat):f1 + 2 * len(fat)] = fat
    r0 = (reserved + nfats * fat_secs) * SECTOR
    img[r0:r0 + len(root)] = root
    img[data_start:data_start + len(data)] = data
    return bytes(img), nclusters, spc


def scan_tree(dirs):
    """把若干磁盘目录合并成一棵 Node 树"""
    root = []

    def ensure_dir(children, name):
        for c in children:
            if c.children is not None and c.name.upper() == name.upper():
                return c
        e = Node(name, children=[])
        children.append(e)
        return e

    for d in dirs:
        for base, subdirs, files in os.walk(d):
            rel = os.path.relpath(base, d)
            cur = root
            if rel != ".":
                for part in rel.split(os.sep):
                    cur = ensure_dir(cur, part).children
            subdirs.sort()
            for fn in sorted(files):
                with open(os.path.join(base, fn), "rb") as fh:
                    cur.append(Node(fn, data=fh.read()))
    return root


if __name__ == "__main__":
    out, mb = sys.argv[1], float(sys.argv[2])
    tree = scan_tree(sys.argv[3:])
    img, n, spc = build_fat16(tree, int(mb * 1024 * 1024))
    with open(out, "wb") as fh:
        fh.write(img)
    print("mkfat: %s  %d bytes  spc=%d clusters=%d" % (out, len(img), spc, n))
