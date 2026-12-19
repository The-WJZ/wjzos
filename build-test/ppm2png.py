"""ppm2png.py — 把 QEMU 的 P6 PPM 截图转成 PNG（不依赖 PIL）
用法: python ppm2png.py <in.ppm> <out.png>
"""
import struct, sys, zlib

src = sys.argv[1] if len(sys.argv) > 1 else "dbg32.ppm"
dst = sys.argv[2] if len(sys.argv) > 2 else src.rsplit(".", 1)[0] + ".png"

d = open(src, "rb").read()
i = 0
toks = []
while len(toks) < 4:
    while d[i:i + 1].isspace():
        i += 1
    if d[i:i + 1] == b'#':
        while d[i:i + 1] not in (b'\n', b''):
            i += 1
        continue
    j = i
    while not d[j:j + 1].isspace():
        j += 1
    toks.append(d[i:j])
    i = j
i += 1
magic, w, h, mx = toks[0], int(toks[1]), int(toks[2]), int(toks[3])
px = d[i:i + w * h * 3]
assert len(px) == w * h * 3, (len(px), w * h * 3)

rows = b''.join(b'\x00' + px[y * w * 3:(y + 1) * w * 3] for y in range(h))


def chunk(t, dat):
    c = t + dat
    return struct.pack('>I', len(dat)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)


png = (b'\x89PNG\r\n\x1a\n'
       + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
       + chunk(b'IDAT', zlib.compress(rows, 6))
       + chunk(b'IEND', b''))
open(dst, "wb").write(png)
print("png:", dst, w, "x", h, len(png), "bytes")
