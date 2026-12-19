import os
p = r"E:\wjzos\build-test\grubmod"
d = open(os.path.join(p, "g.deb"), "rb").read()
pos = 8
while pos + 60 <= len(d):
    h = d[pos:pos+60]
    name = h[0:16].decode().strip().rstrip("/")
    size = int(h[48:58].decode().strip())
    body = d[pos+60:pos+60+size]
    if name.startswith("data.tar"):
        open(os.path.join(p, "data.tar.zst"), "wb").write(body)
        print("wrote", name, size)
    pos += 60 + size + (size & 1)
