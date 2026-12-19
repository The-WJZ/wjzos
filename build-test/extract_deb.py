import os, sys, lzma, io, tarfile

deb = r"E:\wjzos\build-test\grubmod\g.deb"
out = r"E:\wjzos\build-test\grubmod"

data = open(deb, "rb").read()
assert data[:8] == b"!<arch>\n", "not ar"

pos = 8
members = []
while pos + 60 <= len(data):
    hdr = data[pos:pos+60]
    name = hdr[0:16].decode("ascii", "replace").strip().rstrip("/")
    size = int(hdr[48:58].decode("ascii").strip())
    body = data[pos+60:pos+60+size]
    members.append((name, body))
    pos += 60 + size + (size & 1)

print("members:", [m[0] for m in members])

target = None
for name, body in members:
    if name.startswith("data.tar"):
        target = (name, body)
        break

name, body = target
print("data member:", name, len(body))
if name.endswith(".xz"):
    raw = lzma.decompress(body)
elif name.endswith(".zst"):
    print("zstd not supported")
    sys.exit(1)
else:
    import gzip
    raw = gzip.decompress(body)

tf = tarfile.open(fileobj=io.BytesIO(raw))
want = [m for m in tf.getmembers() if m.name.endswith(("virtio.mod", "virtio_pci.mod")) or "i386-pc/virtio" in m.name]
for m in want:
    print("found:", m.name, m.size)
    f = tf.extractfile(m)
    dst = os.path.join(out, os.path.basename(m.name))
    open(dst, "wb").write(f.read())
print("extracted:", os.listdir(out))
